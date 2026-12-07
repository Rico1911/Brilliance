/* ple_trace.h -- opt-in trace of the PLE n-gram gather's row ids (Brilliance, Task 01).
 *
 * OFF by default. BRILLIANCE_PLE_TRACE=<directory> turns it on for every rank of the process; any
 * other value ("", "0", "off") leaves it off, and then nothing below is allocated or called: the
 * issue path tests one null pointer per op (Ctx::ple_trace_).
 *
 * What it does when on, per rank:
 *   - around each `embed_lookup_q` the PLE layer issues on the card, a device event pair times the
 *     gather (BRILLIANCE_PLE_TRACE_TIMING=0 drops the pair), and after it the op's id operand is
 *     copied on the same stream into a pinned staging ring, then a completion event is recorded;
 *   - a writer thread waits for the completion event, appends the record and its ids to
 *     <dir>/ple-trace-p<pid>-r<rank>.bin (format: ple_trace_format.h) and releases the staging.
 *
 * Exactness: the trace only reads the id operand after the gather on the gather's own stream and
 * writes memory nothing else reads; the gather, its operands, its output and the order of every
 * other launch are untouched. The cost is one copy and two or three event records per gather plus
 * the writer's file I/O; it changes timing, so a traced run is never a speed claim.
 *
 * Memory bound: the staging ring is BRILLIANCE_PLE_TRACE_MIB pinned MiB a rank (default 64, 4 to
 * 1024) and at most kMaxInFlight records wait for the writer. When either is exhausted the issuing
 * thread waits at most kWaitMs for the writer; past that the record is written with
 * kPleFlagDropped and no ids, never blocking the step indefinitely or growing memory.
 *
 * Recorded passes (Ctx tapes) replay launches without passing the issue path, so a traced Ctx
 * runs with recorded passes off (Ctx::prepare). The Windows native HIP backend records none
 * anyway.
 */
#pragma once
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ple_trace_format.h"
#include "rad_device.h"
#include "rad_types.h"

namespace rad {

/* The step fields a record carries (filled by Ctx from its RadBatch). */
struct PleTraceMeta {
    uint32_t kind = 0;
    int32_t  step = 0, phase = 0, draft_pass = 0, n_spec = 0, lane = 0;
    int64_t  n_tok = 0, n_seq = 0, n_tok_dec = 0, n_seq_dec = 0;
};

/* Whether BRILLIANCE_PLE_TRACE asks for a trace, and the directory (read once a process). */
bool ple_trace_requested(std::string* dir);
/* Whether BRILLIANCE_COLL_TRACE asks for a collective trace, and the directory (Task 04). */
bool coll_trace_requested(std::string* dir);

class PleTrace {
public:
    /* Null unless ple_trace_requested(). Called on the rank's thread with its device current. */
    static std::unique_ptr<PleTrace> open(int rank, int device);
    /* The collective trace (BRILLIANCE_COLL_TRACE): the same file format and machinery, records of
     * kPleKindColl only, file coll-trace-p<pid>-r<rank>.bin, and a sidecar coll-names-p<pid>-r<rank>.txt
     * naming the collective ops and the kernel rows (sidecar()). */
    static std::unique_ptr<PleTrace> open_coll(int rank, int device);
    /* Immediately before a collective's device launch on `s`: the start stamp (Windows) or the
     * timing event (elsewhere). */
    void coll_before(RadStream s);
    /* A collective launch, after it was issued on `s` (device) or ran (host, `host_ms`). */
    void coll(RadStream s, const PleTraceMeta& meta, uint64_t op_index, uint32_t kernel_id,
              int64_t bytes, int64_t numel, bool host, double host_ms);
    /* The sidecar's stream (null for a PLE trace); lines are written by Ctx. */
    std::FILE* sidecar() const { return side_; }
    /* Whether launches are timed (BRILLIANCE_PLE_TRACE_TIMING, default on). */
    bool timing() const { return timing_; }
    ~PleTrace();

    PleTrace(const PleTrace&) = delete;
    PleTrace& operator=(const PleTrace&) = delete;

    /* Immediately before a device gather's launch on `s`: the timing event, if timing is on. */
    void before(RadStream s);
    /* Immediately after it: the id copy and the completion event. `ids` is the op's id operand
     * (I32), `m_rows` the gather's M, `table` its table operand. */
    void after(RadStream s, const RadTensor& ids, int64_t m_rows, const RadTensor& table,
               const PleTraceMeta& meta);
    /* A host-site gather (libavx) has already read its ids on this thread: copy them now. */
    void host(const RadTensor& ids, int64_t m_rows, const RadTensor& table,
              const PleTraceMeta& meta, double host_ms);

    /* Waits for every outstanding record and closes the file. The caller has synced the streams
     * the copies were issued on. Idempotent; the destructor calls it. */
    void close();

private:
    PleTrace() = default;

    struct Pending {
        PleTraceRecord rec{};
        int64_t  off = -1, bytes = 0, pad = 0;   /* staging, -1 = none */
        RadEvent ev_a = nullptr, ev_b = nullptr, ev_done = nullptr;
    };

    RadEvent take_event();                 /* rank thread; null when none can be had */
    void     give_events(Pending& p);      /* writer thread */
    bool     reserve(int64_t bytes, RadStream s, int64_t* off, int64_t* pad);
    void     fill(PleTraceRecord* r, const RadTensor& table, int64_t m_rows,
                  const PleTraceMeta& meta, uint32_t flags);
    void     push(Pending&& p);
    void     writer_main();
    static std::unique_ptr<PleTrace> open_as(int rank, int device, const std::string& dir,
                                             const char* stem, const char* what);

    int         rank_ = 0, device_ = 0;
    bool        timing_ = true;
    std::FILE*  f_ = nullptr;
    std::FILE*  side_ = nullptr;           /* collective trace's name table */
    const char* what_ = "ple trace";
    std::string path_;
    uint8_t*    ring_mem_ = nullptr;       /* pinned host staging */
    PleRing     ring_;
    uint64_t    seq_ = 0;
    RadEvent    pending_a_ = nullptr;      /* before()'s event, consumed by after() */
    int64_t     stamp_off_ = -1, stamp_pad_ = 0;   /* coll_before()'s staging, consumed by coll() */

    std::mutex              mu_;
    std::condition_variable cv_work_, cv_space_;
    std::deque<Pending>     q_;
    std::vector<RadEvent>   free_events_;
    int64_t                 events_made_ = 0;
    int64_t                 in_flight_ = 0;
    bool                    stop_ = false;
    std::thread             writer_;

    /* Totals, reported at close. */
    int64_t n_records_ = 0, n_ids_ = 0, n_dropped_ = 0, n_bytes_ = 0;
    double  wait_ms_ = 0.0;
    bool    closed_ = false;

public:
    static constexpr int64_t kMaxInFlight = 8192;
    static constexpr int64_t kMaxEvents   = 3 * kMaxInFlight;
    static constexpr int     kWaitMs      = 2000;
};

}  /* namespace rad */
