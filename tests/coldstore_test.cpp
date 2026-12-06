/* coldstore_test.cpp -- unit tests for the KV cold store (B04 S1-S3): the RAM and file records,
 * the file index (presence, CRC, reference counts across a reopen), the tier order RAM -> C: -> F:
 * with its LRU spill, and the refusals the demotion path relies on. No card, no engine. */
#include "rad_test.h"

#include "rad_internal.h"

#include "kvstream/bringup.h"
#include "mem/coldstore.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

using namespace rad;

std::vector<uint8_t> block_bytes_filled(int64_t id, int64_t n) {
    std::vector<uint8_t> v((size_t)n);
    for (size_t i = 0; i < v.size(); ++i) v[i] = (uint8_t)(id * 31 + (int64_t)(i / 4));
    return v;
}

std::string temp_file(const char* name) {
    const std::string p = radtest::tmp_path(name);
    std::error_code ec;
    std::filesystem::remove(p, ec);
    std::filesystem::remove(p + ".idx", ec);
    return p;
}

TEST(coldstore_ram_roundtrip) {
    ColdStore s;
    CHECK_EQ(s.open_ram(1024, 4), RAD_OK);
    CHECK(s.enabled());
    CHECK_EQ(s.block_bytes(), 1024);
    CHECK_EQ(s.blocks(), 4);
    CHECK_EQ(s.bytes(), 4096);
    CHECK(!s.has(0));
    std::vector<uint8_t> got(1024, 0);
    CHECK_EQ(s.get(0, got.data()), RAD_E_NOTFOUND);

    const std::vector<uint8_t> a = block_bytes_filled(2, 1024);
    CHECK_EQ(s.put(2, a.data()), RAD_OK);
    CHECK(s.has(2));
    CHECK_EQ(s.put(2, a.data()), RAD_E_STATE);      /* a block is demoted once */
    CHECK_EQ(s.get(2, got.data()), RAD_OK);
    CHECK(got == a);

    /* A reference pins the block: drop refuses until it is released. */
    CHECK_EQ(s.acquire(2), RAD_OK);
    CHECK_EQ(s.refs(2), 1);
    CHECK_EQ(s.drop(2), RAD_E_STATE);
    CHECK_EQ(s.release(2), RAD_OK);
    CHECK_EQ(s.drop(2), RAD_OK);
    CHECK(!s.has(2));
    CHECK_EQ(s.get(2, got.data()), RAD_E_NOTFOUND);
    CHECK_EQ(s.drop(2), RAD_OK);                    /* dropping again is not an error */

    CHECK_EQ(s.put(-1, a.data()), RAD_E_INVAL);
    CHECK_EQ(s.put(4, a.data()), RAD_E_INVAL);
    CHECK_EQ(s.get(99, got.data()), RAD_E_INVAL);
    CHECK_EQ(s.puts(), 1);
    CHECK_EQ(s.gets(), 1);
    s.close();
    CHECK(!s.enabled());
}

TEST(coldstore_file_roundtrip_and_index) {
    CHECK_EQ(coldstore_stride(1), 4096);
    CHECK_EQ(coldstore_stride(4096), 4096);
    CHECK_EQ(coldstore_stride(4097), 8192);

    const std::string path = temp_file("coldstore-test.dat");
    ColdStore s;
    CHECK_EQ(s.open_file(path.c_str(), 1000, 3, /*keep_existing=*/false, /*allow_buffered=*/true),
             RAD_OK);
    CHECK_EQ(s.backend(), ColdStore::Backend::File);
    std::vector<uint8_t> got(1000, 0);
    CHECK_EQ(s.get(1, got.data()), RAD_E_NOTFOUND);   /* a fresh store is empty, not zeros */
    CHECK(!s.has(1));

    const std::vector<uint8_t> b = block_bytes_filled(1, 1000);
    CHECK_EQ(s.put(1, b.data()), RAD_OK);
    CHECK(s.has(1));
    CHECK_EQ(s.acquire(1), RAD_OK);
    CHECK_EQ(s.drop(1), RAD_E_STATE);                 /* referenced: not dropped */
    CHECK_EQ(s.release(1), RAD_OK);
    CHECK_EQ(s.flush(), RAD_OK);
    s.close();

    /* presence, CRC and refs live in the index: a reopen sees the same block, not "all present". */
    ColdStore r;
    CHECK_EQ(r.open_file(path.c_str(), 1000, 3, /*keep_existing=*/true, /*allow_buffered=*/true),
             RAD_OK);
    CHECK(r.has(1));
    CHECK(!r.has(0));
    CHECK_EQ(r.get(1, got.data()), RAD_OK);
    CHECK(got == b);
    CHECK_EQ(r.get(0, got.data()), RAD_E_NOTFOUND);
    r.close();

    /* Damage to the record is detected, not served. */
    FILE* f = std::fopen(path.c_str(), "r+b");
    REQUIRE(f != nullptr);
    std::fseek(f, (long)coldstore_stride(1000), SEEK_SET);   /* block 1's record */
    const int junk = 0x5a5a5a5a;
    CHECK_EQ(std::fwrite(&junk, sizeof junk, 1, f), 1u);
    std::fclose(f);
    ColdStore d;
    CHECK_EQ(d.open_file(path.c_str(), 1000, 3, true, true), RAD_OK);
    CHECK_EQ(d.get(1, got.data()), RAD_E_IO);
    CHECK_EQ(d.crc_failures(), 1);
    d.close();

    /* A lost index means an empty store, never a licence to read stale bytes. */
    std::error_code ec;
    std::filesystem::remove(path + ".idx", ec);
    ColdStore noidx;
    CHECK_EQ(noidx.open_file(path.c_str(), 1000, 3, true, true), RAD_OK);
    CHECK(!noidx.has(1));
    noidx.close();
    std::filesystem::remove(path, ec);
}

TEST(coldstore_ram_file_parity) {
    const std::string path = temp_file("coldstore-parity.dat");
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
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(path + ".idx", ec);
}

TEST(coldstore_tiers_spill_and_lru) {
    const std::string c = temp_file("coldstore-c.dat");
    const std::string f = temp_file("coldstore-f.dat");
    ColdTiers t;
    /* Two blocks of RAM, four elsewhere; C: is the first file tier, F: the fallback. */
    CHECK_EQ(t.open(1024, 8, /*ram_bytes=*/2048, c.c_str(), f.c_str(), true), RAD_OK);
    std::vector<uint8_t> v(1024), got(1024);
    for (int64_t id = 0; id < 5; ++id) {
        const std::vector<uint8_t> x = block_bytes_filled(id, 1024);
        CHECK_EQ(t.put(id, x.data()), RAD_OK);
    }
    CHECK_EQ(t.tier_blocks_used(0), 2);               /* the newest two stay in RAM */
    CHECK_EQ(t.tier_blocks_used(1), 3);               /* the older three spilled to C: */
    CHECK_EQ(t.tier_of(4), 0);
    CHECK_EQ(t.tier_of(3), 0);
    CHECK_EQ(t.tier_of(0), 1);
    for (int64_t id = 0; id < 5; ++id) {
        CHECK_EQ(t.get(id, got.data()), RAD_OK);
        CHECK(got == block_bytes_filled(id, 1024));
    }

    /* A referenced RAM block is never the victim: its neighbour spills instead. */
    CHECK_EQ(t.acquire(3), RAD_OK);
    const std::vector<uint8_t> x6 = block_bytes_filled(6, 1024);
    CHECK_EQ(t.put(6, x6.data()), RAD_OK);
    CHECK(t.has(3));
    CHECK_EQ(t.tier_of(3), 0);
    CHECK_EQ(t.tier_of(4), 1);                        /* the unreferenced one moved */
    CHECK_EQ(t.release(3), RAD_OK);
    CHECK_EQ(t.drop(6), RAD_OK);
    CHECK_EQ(t.flush(), RAD_OK);
    std::error_code ec;
    std::filesystem::remove(c, ec);
    std::filesystem::remove(c + ".idx", ec);
    std::filesystem::remove(f, ec);
    std::filesystem::remove(f + ".idx", ec);
}

TEST(coldstore_refuses_bad_shapes) {
    ColdStore s;
    CHECK_EQ(s.open_ram(0, 4), RAD_E_INVAL);
    CHECK_EQ(s.open_ram(1024, 0), RAD_E_INVAL);
    CHECK_EQ(s.open_file("", 1024, 4, false, true), RAD_E_INVAL);
    CHECK_EQ(s.open_file(temp_file("coldstore-bad.dat").c_str(), 1024, -1, false, true),
             RAD_E_INVAL);
    CHECK(!s.enabled());
    CHECK_EQ(s.put(0, nullptr), RAD_E_INVAL);
    CHECK_EQ(s.get(0, nullptr), RAD_E_INVAL);
}

TEST(kvstream_window_budget_arithmetic) {
    const int64_t GiB = (int64_t)1 << 30;
    CHECK_EQ(kvstream_window_budget_from(36 * GiB, 21 * GiB, 2 * GiB, 1 * GiB), 12 * GiB);
    CHECK_EQ(kvstream_window_budget_from(36 * GiB, 30 * GiB, 6 * GiB, 1 * GiB), 0);
    CHECK_EQ(kvstream_window_budget_from(36 * GiB, 40 * GiB, 0, 0), 0);
    CHECK_EQ(kvstream_window_budget_from(-1, 21 * GiB, 0, 0), -1);
    CHECK_EQ(kvstream_window_budget_from(0, 0, 0, 0), -1);
}

TEST(coldstore_file_is_usable) {
    const std::string path = temp_file("coldstore-bench.dat");
    const int64_t rec = 8192, n = 8192;   /* 64 MiB */
    ColdStore s;
    CHECK_EQ(s.open_file(path.c_str(), rec, n, false, true), RAD_OK);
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
    std::filesystem::remove(path + ".idx", ec);
}

}  /* namespace */

RAD_TEST_MAIN()
