/* vision_sidecar_cache_test.cpp -- real Windows pipe/SVE/cache path, with a CPU fake reader.
 * The test binary also acts as the worker when invoked with --mmproj; no model or GPU is used. */
#include "rad_test.h"
#include "rad_internal.h"
#include "mm/sidecar.h"
#include "mm/vision_cache.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <barrier>
#include <chrono>

#if defined(_WIN32)
namespace {
using namespace rad::mm;
std::string self_exe;

int fake_reader(const char* mmproj) {
    std::cout << "READY 4 mock\n" << std::flush;
    std::string line;
    while (std::getline(std::cin,line)) {
        if (line == "QUIT") return 0;
        std::istringstream cmd(line);
        std::string op, src, dst;
        cmd >> op >> src >> dst;
        if (op != "ENC" || src.empty() || dst.empty()) return 2;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        std::ifstream in(src,std::ios::binary);
        int b = in.get();
        {
            std::ofstream calls(std::string(mmproj)+".calls",std::ios::app);
            calls << b << '\n';
        }
        if (b == 0) { std::cout << "ERR invalid\n" << std::flush; continue; }
        if (b == 6) return 6; // Crash/disconnect: the parent must invalidate the generation.
        int32_t hdr[5] = {0x31455653,6,3,2,4};
        if (b == 9) { hdr[2]=2; hdr[3]=3; } // Same row count, wrong geometry.
        if (b == 8) { hdr[2]=INT32_MAX; hdr[3]=INT32_MAX; } // Overflow-sized header.
        std::ofstream out(dst,std::ios::binary|std::ios::trunc);
        out.write(reinterpret_cast<const char*>(hdr),sizeof hdr);
        for (int i=0; i<(b==7 ? 23 : 24); ++i) {
            const float f = float(b*32+i); // Exactly representable in BF16.
            out.write(reinterpret_cast<const char*>(&f),sizeof f);
        }
        out.close();
        std::cout << "OK mock\n" << std::flush;
    }
    return 0;
}

int call_count(const std::string& path) {
    std::ifstream in(path);
    int n = 0, v;
    while (in >> v) ++n;
    return n;
}

TEST(vision_sidecar_cache_mock_worker) {
    const std::string mmproj = radtest::tmp_path("mock-mmproj");
    const std::string calls = mmproj + ".calls";
    const std::string temp = std::filesystem::path(mmproj).parent_path().string();
    // Existing reader's ENC protocol uses space-delimited paths.
    if (temp.find_first_of(" \t\r\n") != std::string::npos) SKIP("mock worker requires a space-free temp path");
    std::error_code ec;
    std::filesystem::remove(calls,ec);
    { std::ofstream f(mmproj); f << "mock"; }
    CHECK_EQ(_putenv_s("BRILLIANCE_VISION_SIDECAR",self_exe.c_str()),0);
    CHECK_EQ(_putenv_s("BRILLIANCE_VISION_MMPROJ",mmproj.c_str()),0);
    CHECK_EQ(_putenv_s("BRILLIANCE_VISION_GPU","0"),0);
    CHECK_EQ(_putenv_s("BRILLIANCE_VISION_TIMEOUT_S","5"),0);
    CHECK_EQ(_putenv_s("TEMP",temp.c_str()),0);
    CHECK_EQ(_putenv_s("TMP",temp.c_str()),0);
    VisionCache c(4096);
    VisionCacheKey k{1,2,4,16,2,3};
    std::vector<uint16_t> rows, first;
    bool hit = false;
    std::string why;
    auto encode = [&](const VisionCacheKey& key, uint8_t b) {
        return vision_sidecar_cached_encode(c,key,{b},&rows,&hit,&why);
    };
    CHECK_EQ(encode(k,1),RAD_OK);
    CHECK(!hit);
    CHECK_EQ(rows.size(),24u);
    CHECK_EQ(rows[0],0x4200u); // 32.0
    first=rows;
    const auto epoch=vision_sidecar_generation();
    CHECK(epoch != 0);
    CHECK_EQ(call_count(calls),1);
    CHECK_EQ(encode(k,1),RAD_OK);
    CHECK(hit);
    CHECK(rows==first);
    CHECK_EQ(call_count(calls),1); // No ENC on hit.
    CHECK_EQ(encode(k,2),RAD_OK);
    CHECK(!hit);
    CHECK(rows!=first);
    CHECK_EQ(call_count(calls),2);
    for (uint8_t b : {uint8_t(0),uint8_t(7),uint8_t(8),uint8_t(9)}) {
        CHECK(encode(k,b)<0);
        CHECK(!hit);
        CHECK(encode(k,b)<0);
        CHECK(!hit);
    }
    CHECK_EQ(call_count(calls),10);
    CHECK_EQ(c.size(),2u);
    CHECK_EQ(encode(k,1),RAD_OK);
    CHECK(hit);
    CHECK(rows==first);
    auto k2=k; k2.cap=32;
    CHECK_EQ(encode(k2,1),RAD_OK);
    CHECK(!hit);
    CHECK_EQ(call_count(calls),11);
    CHECK(vision_sidecar_generation()!=epoch);
    CHECK_EQ(c.size(),1u);
    CHECK_EQ(encode(k2,1),RAD_OK);
    CHECK(hit);
    CHECK_EQ(call_count(calls),11);
    CHECK(encode(k2,6)<0);
    CHECK(!hit);
    CHECK_EQ(vision_sidecar_generation(),0u);
    CHECK_EQ(c.size(),0u);
    CHECK_EQ(encode(k2,1),RAD_OK);
    CHECK(!hit);
    CHECK(rows==first);
    CHECK_EQ(call_count(calls),14);
    VisionCache off(0);
    CHECK_EQ(vision_sidecar_cached_encode(off,k2,{1},&rows,&hit,&why),RAD_OK);
    CHECK(!hit);
    CHECK(rows==first);
    CHECK_EQ(vision_sidecar_cached_encode(off,k2,{1},&rows,&hit,&why),RAD_OK);
    CHECK(!hit);
    CHECK(rows==first);
    CHECK_EQ(call_count(calls),16);
    CHECK_EQ(off.bytes(),0u);
    // Separate engines/caches share the worker and its temp files. A concurrent
    // request with a different token cap restarts it. No image may receive
    // another request's bytes or cache rows under the wrong generation.
    VisionCache left(4096), right(4096);
    auto kl=k; kl.cap=48;
    auto kr=k; kr.cap=64;
    std::vector<uint16_t> lrows,rrows;
    bool lhit=false,rhit=false;
    std::string lwhy,rwhy;
    int lrc=-1,rrc=-1;
    for (int i=0;i<4;++i) {
        std::barrier gate(3);
        std::thread a([&]{gate.arrive_and_wait(); lrc=vision_sidecar_cached_encode(left,kl,{3},&lrows,&lhit,&lwhy);});
        std::thread b([&]{gate.arrive_and_wait(); rrc=vision_sidecar_cached_encode(right,kr,{4},&rrows,&rhit,&rwhy);});
        gate.arrive_and_wait();
        a.join(); b.join();
        CHECK_EQ(lrc,RAD_OK); CHECK_EQ(rrc,RAD_OK);
        CHECK_EQ(lrows.size(),24u); CHECK_EQ(rrows.size(),24u);
        if(lrows.size()==24 && rrows.size()==24) {
            CHECK_EQ(lrows[0],0x42c0u); // 96
            CHECK_EQ(rrows[0],0x4300u); // 128
            CHECK_EQ(lrows[23],0x42eeu); // 119
            CHECK_EQ(rrows[23],0x4317u); // 151
        }
    }
    const auto live=vision_sidecar_generation();
    CHECK(live!=0);
    // Switching to either engine must not reuse entries from an earlier worker.
    CHECK_EQ(vision_sidecar_cached_encode(left,kl,{3},&lrows,&lhit,&lwhy),RAD_OK);
    CHECK_EQ(vision_sidecar_cached_encode(right,kr,{4},&rrows,&rhit,&rwhy),RAD_OK);
    CHECK(!rhit);
    CHECK_EQ(lrows[0],0x42c0u);
    CHECK_EQ(rrows[0],0x4300u);

}
} // namespace

int main(int argc,char** argv) {
    if (argc>2 && std::string(argv[1])=="--mmproj") return fake_reader(argv[2]);
    self_exe=std::filesystem::absolute(argv[0]).string();
    return radtest::run_all(argc,argv);
}
#else
TEST(vision_sidecar_cache_mock_worker) { SKIP("Windows sidecar"); }
RAD_TEST_MAIN()
#endif
