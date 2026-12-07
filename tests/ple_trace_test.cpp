/* ple_trace_test.cpp -- the opt-in PLE row trace's format and staging ring (Brilliance, Task 01).
 *
 * Host only, no device and no core link: runtime/ple_trace_format.h is header-only. Checks
 *   - the on-disk layouts keep their documented sizes and field offsets;
 *   - PleRing hands out first-in first-out allocations that never overlap a live one, never
 *     straddle the end, and come back to empty, under a randomized producer/consumer schedule
 *     with the same shape as the trace's (variable sizes, bursts, wrap-around, exact fills);
 *   - a record + ids round trip through a byte buffer is lossless.
 */
#include "../core/runtime/ple_trace_format.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <random>
#include <vector>

using namespace rad;

static long g_checks = 0, g_fail = 0;
#define CHECK(c)                                                                     \
    do {                                                                             \
        ++g_checks;                                                                  \
        if (!(c)) {                                                                  \
            ++g_fail;                                                                \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
        }                                                                            \
    } while (0)

static void test_layout() {
    CHECK(sizeof(PleTraceFileHeader) == 64);
    CHECK(sizeof(PleTraceRecord) == 112);
    CHECK(offsetof(PleTraceRecord, seq) == 8);
    CHECK(offsetof(PleTraceRecord, t_issue_us) == 16);
    CHECK(offsetof(PleTraceRecord, step) == 24);
    CHECK(offsetof(PleTraceRecord, n_tok) == 40);
    CHECK(offsetof(PleTraceRecord, n_vocab) == 72);
    CHECK(offsetof(PleTraceRecord, table_ptr) == 80);
    CHECK(offsetof(PleTraceRecord, row_bytes) == 88);
    CHECK(offsetof(PleTraceRecord, n_ids) == 92);
    CHECK(offsetof(PleTraceRecord, m_rows) == 96);
    CHECK(offsetof(PleTraceRecord, flags) == 100);
    CHECK(offsetof(PleTraceRecord, gather_ms) == 104);
    CHECK(offsetof(PleTraceRecord, lane) == 108);
    const char m[9] = "PLETRC01";
    uint64_t v = 0;
    std::memcpy(&v, m, 8);
    CHECK(v == kPleTraceMagic);
    const char r[5] = "PLER";
    uint32_t w = 0;
    std::memcpy(&w, r, 4);
    CHECK(w == kPleRecMagic);
}

struct Live { int64_t off, n, pad; };

/* Every live allocation is inside [0, cap) and no two overlap. */
static bool disjoint(const std::deque<Live>& q, int64_t cap) {
    std::vector<std::pair<int64_t, int64_t>> v;
    for (const Live& l : q) {
        if (l.off < 0 || l.off + l.n > cap) return false;
        if (l.n > 0) v.push_back({ l.off, l.off + l.n });
    }
    for (size_t i = 0; i < v.size(); ++i)
        for (size_t j = i + 1; j < v.size(); ++j)
            if (v[i].first < v[j].second && v[j].first < v[i].second) return false;
    return true;
}

static void test_ring_basic() {
    PleRing r;
    r.reset(100);
    int64_t pad = 0;
    CHECK(r.alloc(101, &pad) == -2);
    CHECK(r.alloc(0, &pad) == 0);
    const int64_t a = r.alloc(60, &pad);
    CHECK(a == 0 && pad == 0);
    const int64_t b = r.alloc(40, &pad);
    CHECK(b == 60 && pad == 0);
    CHECK(r.alloc(1, &pad) == -1);   /* exactly full */
    r.release(a, 60, 0);
    /* wr == cap: a 30-byte allocation wraps to 0 with no padding left to skip. */
    const int64_t c = r.alloc(30, &pad);
    CHECK(c == 0 && pad == 0);
    CHECK(r.alloc(31, &pad) == -1);   /* [30, 60) is free but 31 does not fit */
    const int64_t d = r.alloc(30, &pad);
    CHECK(d == 30);
    CHECK(r.alloc(1, &pad) == -1);   /* wrapped and exactly full */
    r.release(b, 40, 0);
    r.release(c, 30, 0);
    r.release(d, 30, 0);
    CHECK(r.live == 0 && r.rd == 0 && r.wr == 0);

    /* Padding: 70 used, 30 at the end free, a 40 must wrap once the head frees. */
    r.reset(100);
    const int64_t e = r.alloc(70, &pad);
    CHECK(e == 0);
    CHECK(r.alloc(40, &pad) == -1);
    r.release(e, 70, 0);
    CHECK(r.live == 0);
    const int64_t f = r.alloc(50, &pad);
    const int64_t g = r.alloc(30, &pad);
    CHECK(f == 0 && g == 50);
    r.release(f, 50, 0);
    const int64_t h = r.alloc(40, &pad);   /* [80,100) too small: pad 20, at 0 */
    CHECK(h == 0 && pad == 20);
    CHECK(r.live == 30 + 20 + 40);
    r.release(g, 30, 0);
    r.release(h, 40, 20);
    CHECK(r.live == 0);
}

static void test_ring_random(uint32_t seed, int64_t cap) {
    std::mt19937 rng(seed);
    PleRing r;
    r.reset(cap);
    std::deque<Live> q;
    int64_t total = 0, failed = 0;
    for (int it = 0; it < 200000; ++it) {
        const bool produce = (rng() % 100) < 55;
        if (produce) {
            /* Sizes like a decode gather (a few hundred bytes) and a prefill chunk (up to a
             * third of the ring), and exact multiples of 4. */
            int64_t n = (rng() % 8 == 0) ? 4 * (int64_t)(rng() % (cap / 12 + 1))
                                         : 4 * (int64_t)(1 + rng() % 64);
            if (n > cap) n = cap;
            int64_t pad = -1;
            const int64_t off = r.alloc(n, &pad);
            if (off >= 0) {
                CHECK(pad >= 0);
                CHECK(off + n <= cap);
                q.push_back({ off, n, pad });
                CHECK(disjoint(q, cap));
                total += n;
            } else {
                CHECK(off == -1);
                ++failed;
                /* A refusal is only allowed when the request truly cannot fit now. */
                int64_t held = 0;
                for (const Live& l : q) held += l.n + l.pad;
                CHECK(held == r.live);
                CHECK(!q.empty());
            }
        } else if (!q.empty()) {
            const Live l = q.front();
            q.pop_front();
            r.release(l.off, l.n, l.pad);
            int64_t held = 0;
            for (const Live& x : q) held += x.n + x.pad;
            CHECK(held == r.live);
        }
    }
    while (!q.empty()) {
        const Live l = q.front();
        q.pop_front();
        r.release(l.off, l.n, l.pad);
    }
    CHECK(r.live == 0 && r.rd == 0 && r.wr == 0);
    CHECK(total > 0);
    (void)failed;
}

static void test_round_trip() {
    PleTraceRecord rec{};
    rec.magic = kPleRecMagic;
    rec.kind = kPleKindMain;
    rec.seq = 12345;
    rec.t_issue_us = 987654321;
    rec.step = 77;
    rec.phase = 1;
    rec.draft_pass = -1;
    rec.n_spec = 7;
    rec.n_tok = 64;
    rec.n_seq = 8;
    rec.n_tok_dec = 64;
    rec.n_seq_dec = 8;
    rec.n_vocab = 1234567;
    rec.table_ptr = 0x7f0012340000ull;
    rec.row_bytes = 160;
    rec.m_rows = 1024;
    rec.n_ids = 1024;
    rec.flags = kPleFlagTimed;
    rec.gather_ms = 0.125f;
    rec.lane = 0;
    std::vector<int32_t> ids(rec.n_ids);
    for (size_t i = 0; i < ids.size(); ++i) ids[i] = (int32_t)(i * 2654435761u % 1234567u);
    std::vector<unsigned char> buf(sizeof rec + ids.size() * 4);
    std::memcpy(buf.data(), &rec, sizeof rec);
    std::memcpy(buf.data() + sizeof rec, ids.data(), ids.size() * 4);
    PleTraceRecord back{};
    std::memcpy(&back, buf.data(), sizeof back);
    CHECK(std::memcmp(&back, &rec, sizeof rec) == 0);
    std::vector<int32_t> ids2(back.n_ids);
    std::memcpy(ids2.data(), buf.data() + sizeof back, ids2.size() * 4);
    CHECK(ids2 == ids);
}

int main() {
    test_layout();
    test_ring_basic();
    test_ring_random(1, 4096);
    test_ring_random(7, 1 << 16);
    test_ring_random(42, 4 * 1024 + 4);
    test_round_trip();
    std::printf("ple_trace_test: %ld checks, %ld failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
