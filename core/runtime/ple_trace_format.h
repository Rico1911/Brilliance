/* ple_trace_format.h -- the opt-in PLE row trace's file format and its staging ring.
 *
 * Brilliance (Task 01, PLE working-set measurement). Header-only and free of any device call, so
 * the format and the ring are unit-tested on the host (tests/ple_trace_test.cpp); the writer that
 * uses them is runtime/ple_trace.h.
 *
 * ============================== WHAT IS RECORDED ==============================
 *
 * One record per issued n-gram gather (`embed_lookup_q` over the PLE table): the row ids the
 * gather reads, in the order the op's id operand holds them, and the step's shape. No token id,
 * no prompt text and no sampled output: a row id is a hash of three token ids taken modulo a head's
 * vocabulary (rad_block_ple.h), the same anonymised quantity the cache would key on.
 *
 *   file    = PleTraceFileHeader, then records until EOF (a killed process leaves a valid prefix)
 *   record  = PleTraceRecord, then n_ids int32 row ids (absolute table rows, as the gather reads)
 *
 * Little-endian, fixed-width fields, no padding the compiler chooses (static_asserts below).
 */
#pragma once
#include <cstddef>
#include <cstdint>

namespace rad {

static constexpr uint64_t kPleTraceMagic   = 0x3130435254454c50ull;   /* "PLETRC01" */
static constexpr uint32_t kPleTraceVersion = 1;
static constexpr uint32_t kPleRecMagic     = 0x52454c50u;             /* "PLER" */

/* Record kinds: the step's own gather, or a draft pass's hint gather (rad_block_ple.h). */
/* kPleKindColl (Task 04, BRILLIANCE_COLL_TRACE): a collective launch, no ids. Its record reuses
 * the gather fields: table_ptr = the program's op index, row_bytes = message bytes (operand 0),
 * m_rows = message elements, n_vocab = the resolved kernel row's id in the sidecar name table,
 * gather_ms = the device event pair around the launch (peer wait included). */
enum : uint32_t { kPleKindMain = 1, kPleKindHint = 2, kPleKindColl = 3 };

/* Record flags. */
enum : uint32_t {
    kPleFlagDropped   = 1u,   /* the ring had no room within the wait bound: ids not recorded */
    kPleFlagHostGather = 2u,  /* a host-site gather (libavx): ids copied on the issuing thread */
    kPleFlagTimed     = 4u,   /* gather_ms holds a device event pair around the launch */
    kPleFlagStamped   = 8u,   /* Task 04, a collective record: two u64 card wall-clock stamps
                                 (100 MHz) before and after the launch follow it (n_ids = 4) */
};

#pragma pack(push, 1)
struct PleTraceFileHeader {
    uint64_t magic;          /* kPleTraceMagic */
    uint32_t version;        /* kPleTraceVersion */
    int32_t  rank;
    uint32_t pid;
    int32_t  device;
    int64_t  epoch_us;       /* steady-clock microseconds of the process-wide trace epoch */
    uint8_t  reserved[32];
};

struct PleTraceRecord {
    uint32_t magic;          /* kPleRecMagic */
    uint32_t kind;           /* kPleKindMain / kPleKindHint */
    uint64_t seq;            /* per rank, from 0, in issue order */
    int64_t  t_issue_us;     /* steady clock, relative to the file header's epoch */
    int32_t  step;           /* RadBatch::step */
    int32_t  phase;          /* RadBatch::phase */
    int32_t  draft_pass;     /* RadBatch::draft_pass */
    int32_t  n_spec;         /* RadBatch::n_spec */
    int64_t  n_tok;          /* RadBatch::n_tok */
    int64_t  n_seq;          /* RadBatch::n_seq */
    int64_t  n_tok_dec;      /* decode tokens of the step (batch_split) */
    int64_t  n_seq_dec;      /* decode sequences of the step */
    int64_t  n_vocab;        /* table rows the gather addresses */
    uint64_t table_ptr;      /* the table's address on this rank: equal across ranks = one copy */
    uint32_t row_bytes;      /* bytes of one table row as stored (codes; the scale is one value) */
    uint32_t n_ids;          /* row ids following this header (0 when dropped) */
    uint32_t m_rows;         /* the gather's M (rows it reads); n_ids == m_rows unless dropped */
    uint32_t flags;          /* kPleFlag* */
    float    gather_ms;      /* device event pair around the gather launch; -1 when not timed */
    int32_t  lane;
};
#pragma pack(pop)

static_assert(sizeof(PleTraceFileHeader) == 64, "PleTraceFileHeader layout");
static_assert(sizeof(PleTraceRecord) == 112, "PleTraceRecord layout");

/* A byte ring with first-in first-out allocations: the issuing thread allocates the staging the
 * next gather's ids are copied into, the writer releases allocations in the same order once their
 * copy has landed and been written out. An allocation never straddles the end: the tail that does
 * not fit is padding, released with the allocation that skipped it. */
struct PleRing {
    int64_t cap  = 0;   /* bytes */
    int64_t rd   = 0;   /* start of the oldest live allocation (or its padding) */
    int64_t wr   = 0;   /* end of the newest */
    int64_t live = 0;   /* bytes held, padding included */

    void reset(int64_t bytes) { cap = bytes; rd = wr = live = 0; }

    /* The offset of `n` free bytes and the padding skipped to reach them, or -1 when the ring
     * cannot hold them now (-2: never, n > cap). */
    int64_t alloc(int64_t n, int64_t* pad) {
        *pad = 0;
        if (n <= 0) return n == 0 ? 0 : -2;
        if (n > cap) return -2;
        if (live == 0) rd = wr = 0;
        if (live > 0 && wr == rd) return -1;            /* full, wrapped exactly */
        if (wr >= rd) {
            if (cap - wr >= n) {
                const int64_t off = wr;
                wr += n;
                live += n;
                return off;
            }
            if (rd >= n) {
                /* Wrap: the tail [wr, cap) is padding. [0, n) is free because rd >= n; rd == n
                 * leaves wr == rd with live > 0, which the full test above reads as full. */
                *pad = cap - wr;
                wr = n;
                live += *pad + n;
                return 0;
            }
            return -1;
        }
        /* Wrapped live region: free bytes are [wr, rd). */
        if (rd - wr >= n) {
            const int64_t off = wr;
            wr += n;
            live += n;
            return off;
        }
        return -1;
    }

    /* Releases the oldest allocation: the one at `off` of `n` bytes after `pad` bytes of padding. */
    void release(int64_t off, int64_t n, int64_t pad) {
        if (n == 0 && pad == 0) return;   /* alloc(0) held nothing */
        live -= pad + n;
        rd = off + n;
        if (rd >= cap) rd -= cap;
        if (live <= 0) { live = 0; rd = wr = 0; }
    }
};

}  /* namespace rad */
