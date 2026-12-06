/* coldstore_test.cpp -- unit tests for the KV cold store (B04 S1-S3): the RAM tier, the file tier
 * with a 4 KiB record pitch, byte parity between them, the absent/present transitions, and the
 * refusals a demotion path relies on. No card, no engine. */
#include "rad_test.h"

#include "mem/coldstore.h"

#include "rad_internal.h"

#include "kvstream/bringup.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

using namespace rad;

/* A deterministic block: the id in every 4th byte, so a wrong record is visible. */
std::vector<uint8_t> block_bytes_filled(int64_t id, int64_t n) {
    std::vector<uint8_t> v((size_t)n);
    for (size_t i = 0; i < v.size(); ++i) v[i] = (uint8_t)(id * 31 + (int64_t)(i / 4));
    return v;
}

std::string temp_file(const char* name) {
    std::filesystem::path p = std::filesystem::temp_directory_path() / name;
    std::error_code ec;
    std::filesystem::remove(p, ec);
    return p.string();
}

TEST(coldstore_ram_roundtrip) {
    ColdStore s;
    CHECK_EQ(s.open_ram(1024, 4), RAD_OK);
    CHECK(s.enabled());
    CHECK_EQ(s.block_bytes(), 1024);
    CHECK_EQ(s.blocks(), 4);
    CHECK_EQ(s.bytes(), 4096);
    CHECK(!s.has(0));
    CHECK_EQ(s.get(0, nullptr), RAD_E_INVAL);
    std::vector<uint8_t> zero(1024, 0);
    CHECK_EQ(s.get(0, zero.data()), RAD_E_NOTFOUND);

    const std::vector<uint8_t> a = block_bytes_filled(2, 1024);
    CHECK_EQ(s.put(2, a.data()), RAD_OK);
    CHECK(s.has(2));
    CHECK_EQ(s.put(2, a.data()), RAD_E_STATE);   /* a block is demoted once */
    std::vector<uint8_t> got(1024, 0);
    CHECK_EQ(s.get(2, got.data()), RAD_OK);
    CHECK(got == a);
    CHECK_EQ(s.drop(2), RAD_OK);
    CHECK(!s.has(2));
    CHECK_EQ(s.get(2, got.data()), RAD_E_NOTFOUND);
    CHECK_EQ(s.drop(2), RAD_OK);                  /* dropping again is not an error */

    CHECK_EQ(s.put(-1, a.data()), RAD_E_INVAL);
    CHECK_EQ(s.put(4, a.data()), RAD_E_INVAL);
    CHECK_EQ(s.get(99, got.data()), RAD_E_INVAL);
    CHECK_EQ(s.puts(), 1);
    CHECK_EQ(s.gets(), 1);
    CHECK_EQ(s.bytes_in(), 1024);
    CHECK_EQ(s.bytes_out(), 1024);
    s.close();
    CHECK(!s.enabled());
}

TEST(coldstore_file_roundtrip_and_pitch) {
    CHECK_EQ(coldstore_stride(1), 4096);
    CHECK_EQ(coldstore_stride(4096), 4096);
    CHECK_EQ(coldstore_stride(4097), 8192);

    const std::string path = temp_file("coldstore-test.sve");
    ColdStore s;
    CHECK_EQ(s.open_file(path.c_str(), 1000, 3, /*keep_existing=*/false, /*allow_buffered=*/true),
             RAD_OK);
    CHECK(s.enabled());
    CHECK_EQ(s.backend(), ColdStore::Backend::File);
    CHECK_EQ(s.block_bytes(), 1000);

    std::vector<uint8_t> got(1000, 0);
    CHECK_EQ(s.get(1, got.data()), RAD_OK);       /* a fresh store reads zeros, not garbage */
    std::vector<uint8_t> zero(1000, 0);
    CHECK(got == zero);

    const std::vector<uint8_t> b = block_bytes_filled(1, 1000);
    CHECK_EQ(s.put(1, b.data()), RAD_OK);
    CHECK_EQ(s.get(1, got.data()), RAD_OK);
    CHECK(got == b);
    CHECK_EQ(s.flush(), RAD_OK);
    s.close();

    /* Reopening keeps the record: a demotion survives a restart of the store object. */
    ColdStore r;
    CHECK_EQ(r.open_file(path.c_str(), 1000, 3, /*keep_existing=*/true, /*allow_buffered=*/true),
             RAD_OK);
    std::vector<uint8_t> again(1000, 0);
    CHECK_EQ(r.get(1, again.data()), RAD_OK);
    CHECK(again == b);
    r.close();

    /* A store whose file is shorter than its shape is refused instead of reading a short record. */
    std::error_code ec;
    std::filesystem::resize_file(path, 4096, ec);
    ColdStore t;
    CHECK_EQ(t.open_file(path.c_str(), 1000, 3, /*keep_existing=*/true, /*allow_buffered=*/true),
             RAD_E_IO);
    CHECK(!t.enabled());
    std::filesystem::remove(path, ec);
}

TEST(coldstore_ram_file_parity) {
    const std::string path = temp_file("coldstore-parity.sve");
    ColdStore ram, file;
    CHECK_EQ(ram.open_ram(777, 8), RAD_OK);
    CHECK_EQ(file.open_file(path.c_str(), 777, 8, false, true), RAD_OK);
    for (int64_t id = 0; id < 8; ++id) {
        const std::vector<uint8_t> v = block_bytes_filled(id * 7 + 1, 777);
        CHECK_EQ(ram.put(id, v.data()), RAD_OK);
        CHECK_EQ(file.put(id, v.data()), RAD_OK);
    }
    std::vector<uint8_t> a(777), b(777);
    for (int64_t id = 0; id < 8; ++id) {
        CHECK_EQ(ram.get(id, a.data()), RAD_OK);
        CHECK_EQ(file.get(id, b.data()), RAD_OK);
        CHECK(a == b);
    }
    CHECK_EQ(ram.drop(3), RAD_OK);
    CHECK_EQ(file.drop(3), RAD_OK);
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST(coldstore_refuses_bad_shapes) {
    ColdStore s;
    CHECK_EQ(s.open_ram(0, 4), RAD_E_INVAL);
    CHECK_EQ(s.open_ram(1024, 0), RAD_E_INVAL);
    CHECK_EQ(s.open_file("", 1024, 4, false, true), RAD_E_INVAL);
    CHECK_EQ(s.open_file(temp_file("coldstore-bad.sve").c_str(), 1024, -1, false, true),
             RAD_E_INVAL);
    CHECK(!s.enabled());
    CHECK_EQ(s.put(0, nullptr), RAD_E_INVAL);
    CHECK_EQ(s.get(0, nullptr), RAD_E_INVAL);
}

TEST(kvstream_window_budget_arithmetic) {
    const int64_t GiB = (int64_t)1 << 30;
    /* 36 GiB cap, 21 GiB already pinned, 2 GiB still to come, 1 GiB headroom. */
    CHECK_EQ(kvstream_window_budget_from(36 * GiB, 21 * GiB, 2 * GiB, 1 * GiB), 12 * GiB);
    /* Nothing left is zero, never negative. */
    CHECK_EQ(kvstream_window_budget_from(36 * GiB, 30 * GiB, 6 * GiB, 1 * GiB), 0);
    CHECK_EQ(kvstream_window_budget_from(36 * GiB, 40 * GiB, 0, 0), 0);
    /* No cap (lifted): -1, the caller falls back to RAM headroom. */
    CHECK_EQ(kvstream_window_budget_from(-1, 21 * GiB, 0, 0), -1);
    CHECK_EQ(kvstream_window_budget_from(0, 0, 0, 0), -1);
}

TEST(coldstore_file_is_usable) {
    /* A demotion-sized transfer through the file backend: 64 MiB in 8 KiB records, timed, so a
     * machine whose volume refuses O_DIRECT shows up as the buffered fallback it is. */
    const std::string path = temp_file("coldstore-bench.sve");
    const int64_t rec = 8192, n = 8192;   /* 64 MiB */
    ColdStore s;
    const int rc = s.open_file(path.c_str(), rec, n, false, true);
    CHECK_EQ(rc, RAD_OK);
    std::vector<uint8_t> buf((size_t)rec, 0x5a), out((size_t)rec, 0);
    const auto t0 = std::chrono::steady_clock::now();
    for (int64_t i = 0; i < n; ++i) CHECK_EQ(s.put(i, buf.data()), RAD_OK);
    for (int64_t i = 0; i < n; ++i) CHECK_EQ(s.get(i, out.data()), RAD_OK);
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0).count();
    CHECK(out == buf);
    std::printf("  coldstore file: %.1f MiB written + read in %.1f ms (%.0f MiB/s)\n",
                (double)(rec * n) / (1024.0 * 1024.0), ms,
                ms > 0 ? 2.0 * (double)(rec * n) / (1024.0 * 1024.0) / (ms / 1000.0) : 0.0);
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

}  /* namespace */

RAD_TEST_MAIN()
