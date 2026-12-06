/* vision_cache_test.cpp -- host-only exact external-encoder cache tests. */
#include "rad_test.h"
#include "mm/vision_cache.h"

using namespace rad::mm;

TEST(vision_cache_budget_parse) {
    CHECK_EQ(vision_cache_budget(nullptr), 0u);
    for (auto s : {"", "-1", "+1", " 1", "1.5", "1M", "1025", "99999999999999999"})
        CHECK_EQ(vision_cache_budget(s), 0u);
    CHECK_EQ(vision_cache_budget("0"), 0u);
    CHECK_EQ(vision_cache_budget("128"), 128u * 1024 * 1024);
    CHECK_EQ(vision_cache_budget("1024"), 1024u * 1024 * 1024);
    VisionCacheKey large{1,2,2048,16384,128,128};
    CHECK(large.valid_rows(33554432)); // 4096x4096: 16,384 image tokens.
    CHECK(!large.valid_rows(33554431));
    large.cap=16383;
    CHECK(!large.valid_rows(33554432));
}

TEST(vision_cache_exact_rows_and_collision) {
    VisionCache c(4096);
    VisionCacheKey k{1, 2, 4, 16, 2, 3};
    std::vector<uint8_t> a{1,2,3}, b{1,2,4};
    std::vector<uint16_t> want(24), got;
    for (size_t i = 0; i < want.size(); ++i) want[i] = (uint16_t)(0x3f80 + i);
    CHECK(!c.put(k,a,want)); // No READY generation yet.
    CHECK(!c.get(k,a,&got));
    c.generation(1);
    CHECK(!c.get(k,a,&got));
    CHECK(c.put(k,a,want));
    CHECK(!c.get(k,b,&got)); // Forced same hash, different bytes.
    CHECK(c.get(k,a,&got));
    CHECK(got == want);
    got[0] = 0;
    CHECK(c.get(k,a,&got));
    CHECK(got == want); // Requests do not alias the cache.
    CHECK_EQ(c.stats().hits,2u);
    CHECK_EQ(c.stats().misses,3u);
    auto changed = k; changed.cap++;
    CHECK(!c.get(changed,a,&got));
    changed = k; changed.dim++;
    CHECK(!c.get(changed,a,&got));
    changed = k; changed.h = 3; changed.w = 2;
    CHECK(!c.get(changed,a,&got));
    changed = k; changed.hi++;
    CHECK(!c.get(changed,a,&got));
    CHECK(!c.put(k,a,std::vector<uint16_t>(23)));
    changed = k; changed.cap = 5;
    CHECK(!c.put(changed,a,want));
    changed = k; changed.dim = INT64_MAX;
    CHECK(!c.put(changed,a,want));
}

TEST(vision_cache_lru_budget_and_oversize) {
    VisionCacheKey k{1,2,2,8,2,2};
    std::vector<uint8_t> a{1}, b{2}, d{3};
    std::vector<uint16_t> rows(8,0x3f80), got;
    VisionCache probe(4096); probe.generation(1);
    CHECK(probe.put(k,a,rows));
    VisionCache c(probe.bytes()*2); c.generation(1);
    CHECK(c.put(k,a,rows));
    CHECK(c.put(k,b,rows));
    CHECK(c.get(k,a,&got));
    CHECK(c.put(k,d,rows));
    CHECK(!c.get(k,b,&got));
    CHECK(c.get(k,a,&got));
    CHECK(c.get(k,d,&got));
    CHECK_EQ(c.stats().evictions,1u);
    CHECK(c.bytes() <= c.budget());
    CHECK(!c.put(k,std::vector<uint8_t>(c.budget()),rows));
    CHECK_EQ(c.stats().evictions,1u);
    CHECK_EQ(c.size(),2u);
    CHECK(c.get(k,a,&got));
    CHECK(c.get(k,d,&got));
}

TEST(vision_cache_restart_and_conflicting_rows) {
    VisionCache c(4096); c.generation(1);
    VisionCacheKey k{1,2,2,8,2,2};
    std::vector<uint8_t> a{1};
    std::vector<uint16_t> rows(8,0x3f80), got;
    CHECK(c.put(k,a,rows));
    CHECK(c.put(k,a,rows));
    CHECK_EQ(c.size(),1u);
    c.generation(1);
    CHECK(c.get(k,a,&got));
    auto other = rows; other[0]++;
    CHECK(!c.put(k,a,other));
    CHECK(!c.get(k,a,&got));
    CHECK_EQ(c.bytes(),0u);
    CHECK(c.put(k,a,rows));
    c.generation(2);
    CHECK_EQ(c.bytes(),0u);
    CHECK(!c.get(k,a,&got));
    CHECK(c.put(k,a,other));
    CHECK(c.get(k,a,&got));
    CHECK(got == other);
}

TEST(vision_cache_disabled_and_many_entries) {
    VisionCacheKey k{1,2,2,8,2,2};
    std::vector<uint16_t> rows(8,0x3f80), got;
    VisionCache off(0); off.generation(1);
    CHECK(!off.put(k,{1},rows));
    CHECK(!off.get(k,{1},&got));
    CHECK_EQ(off.bytes(),0u);
    VisionCache c(1024*1024); c.generation(1);
    for (int i=0; i<300; ++i) {
        k.lo = i;
        CHECK(c.put(k,{1},rows));
        CHECK(c.bytes() <= c.budget());
        CHECK(c.size() <= 256);
    }
    CHECK_EQ(c.size(),256u);
    CHECK_EQ(c.stats().evictions,44u);
    k.lo=0;
    CHECK(!c.get(k,{1},&got));
    k.lo=299;
    CHECK(c.get(k,{1},&got));
    CHECK(got == rows);
}

RAD_TEST_MAIN()
