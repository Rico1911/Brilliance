/* ple_trace.cpp -- see ple_trace.h. Brilliance, Task 01 (PLE working-set measurement). */
#include "runtime/ple_trace.h"

#include "../rad_internal.h"
#include "../device/device.h"
#include "rad_device.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#if defined(_WIN32)
#include <process.h>
#define PLE_GETPID() ((uint32_t)_getpid())
#else
#include <unistd.h>
#define PLE_GETPID() ((uint32_t)getpid())
#endif

namespace rad {

namespace {

int64_t steady_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

/* One epoch a process, so the ranks' timestamps compare. */
int64_t trace_epoch_us() {
    static const int64_t e = steady_us();
    return e;
}

int64_t env_int(const char* name, int64_t dflt, int64_t lo, int64_t hi) {
    const char* v = std::getenv(name);
    if (!v || !*v) return dflt;
    char* end = nullptr;
    const long long x = std::strtoll(v, &end, 10);
    if (end == v) return dflt;
    return x < lo ? lo : x > hi ? hi : (int64_t)x;
}

int64_t dtype_bytes_x8(uint32_t dt) {   /* bits */
    const int b = rad_dtype_bits((int)dt);
    return b > 0 ? b : 0;
}

}  /* namespace */

bool ple_trace_requested(std::string* dir) {
    const char* v = std::getenv("BRILLIANCE_PLE_TRACE");
    if (!v || !*v || !std::strcmp(v, "0") || !std::strcmp(v, "off") || !std::strcmp(v, "OFF"))
        return false;
    if (dir) *dir = v;
    return true;
}

bool coll_trace_requested(std::string* dir) {
    const char* v = std::getenv("BRILLIANCE_COLL_TRACE");
    if (!v || !*v || !std::strcmp(v, "0") || !std::strcmp(v, "off") || !std::strcmp(v, "OFF"))
        return false;
    if (dir) *dir = v;
    return true;
}

std::unique_ptr<PleTrace> PleTrace::open(int rank, int device) {
    std::string dir;
    if (!ple_trace_requested(&dir)) return nullptr;
    return open_as(rank, device, dir, "ple-trace", "ple trace");
}

std::unique_ptr<PleTrace> PleTrace::open_coll(int rank, int device) {
    std::string dir;
    if (!coll_trace_requested(&dir)) return nullptr;
    std::unique_ptr<PleTrace> t = open_as(rank, device, dir, "coll-trace", "coll trace");
    if (t) {
        const std::string sp = dir + "/coll-names-p" + std::to_string(PLE_GETPID()) + "-r" +
                               std::to_string(rank) + ".txt";
        t->side_ = std::fopen(sp.c_str(), "w");
    }
    return t;
}

std::unique_ptr<PleTrace> PleTrace::open_as(int rank, int device, const std::string& dir,
                                            const char* stem, const char* what) {
    std::unique_ptr<PleTrace> t(new PleTrace());
    t->what_ = what;
    t->rank_ = rank;
    t->device_ = device;
    t->timing_ = env_int("BRILLIANCE_PLE_TRACE_TIMING", 1, 0, 1) != 0;
    const int64_t mib = env_int("BRILLIANCE_PLE_TRACE_MIB", 64, 4, 1024);

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const uint32_t pid = PLE_GETPID();
    t->path_ = dir + "/" + stem + "-p" + std::to_string(pid) + "-r" + std::to_string(rank) + ".bin";
    t->f_ = std::fopen(t->path_.c_str(), "wb");
    if (!t->f_) {
        RAD_WARN("%s: rank %d cannot open %s; the trace is off for this rank", what, rank,
                 t->path_.c_str());
        return nullptr;
    }
    std::setvbuf(t->f_, nullptr, _IOFBF, 4 << 20);

    t->ring_mem_ = (uint8_t*)rad_dev_alloc(mib << 20, RAD_MEM_HOST_PINNED);
    if (!t->ring_mem_) {
        RAD_WARN("%s: rank %d could not pin a %lld MiB staging ring; the trace is off for "
                 "this rank", what, rank, (long long)mib);
        std::fclose(t->f_);
        t->f_ = nullptr;
        return nullptr;
    }
    t->ring_.reset(mib << 20);

    PleTraceFileHeader h{};
    h.magic = kPleTraceMagic;
    h.version = kPleTraceVersion;
    h.rank = rank;
    h.pid = pid;
    h.device = device;
    h.epoch_us = trace_epoch_us();
    std::fwrite(&h, sizeof h, 1, t->f_);
    std::fflush(t->f_);

    t->writer_ = std::thread([p = t.get()] { p->writer_main(); });
    RAD_INFO("%s: ON rank %d -> %s; %lld MiB pinned staging, launch "
             "timing %s. A traced run is a measurement, not a speed reference.",
             what, rank, t->path_.c_str(), (long long)mib, t->timing_ ? "on" : "off");
    return t;
}

PleTrace::~PleTrace() { close(); }

RadEvent PleTrace::take_event() {
    std::unique_lock<std::mutex> lk(mu_);
    if (!free_events_.empty()) {
        RadEvent e = free_events_.back();
        free_events_.pop_back();
        return e;
    }
    if (events_made_ >= kMaxEvents) return nullptr;
    ++events_made_;
    lk.unlock();
    RadEvent e = nullptr;
    if (rad_event_create(&e) < 0) {
        std::lock_guard<std::mutex> g(mu_);
        --events_made_;
        return nullptr;
    }
    return e;
}

void PleTrace::give_events(Pending& p) {
    std::lock_guard<std::mutex> g(mu_);
    for (RadEvent e : { p.ev_a, p.ev_b, p.ev_done })
        if (e) free_events_.push_back(e);
    p.ev_a = p.ev_b = p.ev_done = nullptr;
}

/* Room in the ring and a free in-flight slot, waiting for the writer at most kWaitMs. */
bool PleTrace::reserve(int64_t bytes, RadStream s, int64_t* off, int64_t* pad) {
    const auto t0 = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lk(mu_);
    bool submitted = false;
    for (;;) {
        if (in_flight_ < kMaxInFlight) {
            const int64_t o = ring_.alloc(bytes, pad);
            if (o >= 0) {
                *off = o;
                ++in_flight_;
                break;
            }
            if (o == -2) return false;   /* larger than the whole ring */
        }
        if (in_flight_ == 0) return false;   /* nothing the writer could release */
        /* The writer waits on events this thread recorded; HIP on Windows may still hold them in
         * its batch (rad_dev_submit, device.h), so hand them to the card before waiting. */
#if defined(_WIN32)
        if (!submitted && s) {
            lk.unlock();
            rad_dev_submit(s);
            lk.lock();
            submitted = true;
            continue;
        }
#else
        (void)s;
        (void)submitted;
#endif
        const auto waited = std::chrono::steady_clock::now() - t0;
        if (waited >= std::chrono::milliseconds(kWaitMs)) return false;
        cv_space_.wait_for(lk, std::chrono::milliseconds(kWaitMs) - waited);
    }
    wait_ms_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
                    .count();
    return true;
}

void PleTrace::fill(PleTraceRecord* r, const RadTensor& table, int64_t m_rows,
                    const PleTraceMeta& meta, uint32_t flags) {
    std::memset(r, 0, sizeof *r);
    r->magic = kPleRecMagic;
    r->kind = meta.kind;
    r->seq = seq_++;
    r->t_issue_us = steady_us() - trace_epoch_us();
    r->step = meta.step;
    r->phase = meta.phase;
    r->draft_pass = meta.draft_pass;
    r->n_spec = meta.n_spec;
    r->n_tok = meta.n_tok;
    r->n_seq = meta.n_seq;
    r->n_tok_dec = meta.n_tok_dec;
    r->n_seq_dec = meta.n_seq_dec;
    r->n_vocab = table.rank >= 1 ? table.shape[0] : 0;
    r->table_ptr = (uint64_t)(uintptr_t)table.data;
    r->row_bytes = table.rank >= 2
                       ? (uint32_t)(table.shape[table.rank - 1] * dtype_bytes_x8(table.dtype) / 8)
                       : 0;
    r->m_rows = (uint32_t)m_rows;
    r->flags = flags;
    r->gather_ms = -1.0f;
    r->lane = meta.lane;
}

void PleTrace::before(RadStream s) {
    if (closed_ || !timing_) return;
    if (pending_a_) {   /* an unpaired before(): reuse its event */
        rad_event_record(pending_a_, s);
        return;
    }
    pending_a_ = take_event();
    if (pending_a_ && rad_event_record(pending_a_, s) < 0) {
        Pending p;
        p.ev_a = pending_a_;
        give_events(p);
        pending_a_ = nullptr;
    }
}

void PleTrace::after(RadStream s, const RadTensor& ids, int64_t m_rows, const RadTensor& table,
                     const PleTraceMeta& meta) {
    if (closed_) return;
    Pending p;
    p.ev_a = pending_a_;
    pending_a_ = nullptr;
    int64_t numel = rad_tensor_numel(&ids);
    if (ids.dtype != RAD_I32) numel = 0;   /* not the expected operand: record the shape only */
    const int64_t n = m_rows < numel ? m_rows : numel;
    const int64_t bytes = n * (int64_t)sizeof(int32_t);
    uint32_t flags = 0;

    if (p.ev_a) {
        p.ev_b = take_event();
        if (p.ev_b && rad_event_record(p.ev_b, s) < 0) {
            give_events(p);   /* returns a and b */
        }
    }
    int64_t off = -1, pad = 0;
    p.ev_done = take_event();
    const bool room = p.ev_done && (bytes == 0 || reserve(bytes, s, &off, &pad));
    if (room && bytes > 0) {
        if (rad_memcpy_async(ring_mem_ + off, ids.data, bytes, s) < 0) {
            std::lock_guard<std::mutex> g(mu_);
            /* Nothing was allocated after this one yet: undo it in place (a wrapped allocation
             * also gives back the padding it skipped). */
            ring_.wr = pad > 0 ? ring_.cap - pad : off;
            ring_.live -= pad + bytes;
            if (ring_.live <= 0) ring_.reset(ring_.cap);
            --in_flight_;
            off = -1;
            flags |= kPleFlagDropped;
        }
    } else if (bytes > 0) {
        flags |= kPleFlagDropped;   /* recorded without ids; still timed if the pair exists */
    }
    fill(&p.rec, table, m_rows, meta, flags | (p.ev_a && p.ev_b ? kPleFlagTimed : 0u));
    if (off >= 0) {
        p.off = off;
        p.bytes = bytes;
        p.pad = pad;
        p.rec.n_ids = (uint32_t)n;
    }
    if (p.ev_done && rad_event_record(p.ev_done, s) < 0) {
        /* No completion mark: the writer would have nothing to wait on. Sync here instead; this is
         * an error path of a diagnostic, never taken on a healthy device. */
        rad_stream_sync(s);
        Pending q;
        q.ev_done = p.ev_done;
        give_events(q);
        p.ev_done = nullptr;
    }
    if (!p.ev_done) {
        /* No event could be had at all: the ids, if any were copied, are synced above. */
        if (p.off >= 0) rad_stream_sync(s);
    }
    push(std::move(p));
}

#if defined(_WIN32) && defined(RAD_HAVE_HIP) && RAD_HAVE_HIP
#define PLE_STAMP 1
extern "C" int brl_hip_stamp(void* dst, void* stream);   /* win/device/hip_copy.hip */
#else
#define PLE_STAMP 0
#endif

void PleTrace::coll_before(RadStream s) {
    if (closed_ || !timing_) return;
#if PLE_STAMP
    /* An unconsumed stamp (the launch failed): stamp it again. */
    if (stamp_off_ < 0 && !reserve(16, s, &stamp_off_, &stamp_pad_)) {
        stamp_off_ = -1;
        return;
    }
    if (brl_hip_stamp(ring_mem_ + stamp_off_, s) < 0) (void)0;   /* coll() records it as dropped */
#else
    before(s);
#endif
}

void PleTrace::coll(RadStream s, const PleTraceMeta& meta, uint64_t op_index, uint32_t kernel_id,
                    int64_t bytes, int64_t numel, bool host, double host_ms) {
    if (closed_) return;
    Pending p;
#if PLE_STAMP
    if (!host) {
        RadTensor none{};
        const int64_t off = stamp_off_, pad = stamp_pad_;
        stamp_off_ = -1;
        stamp_pad_ = 0;
        uint32_t flags = 0;
        if (off >= 0 && brl_hip_stamp(ring_mem_ + off + 8, s) == 0) flags |= kPleFlagStamped;
        else if (timing_) flags |= kPleFlagDropped;
        fill(&p.rec, none, numel, meta, flags);
        p.rec.kind = kPleKindColl;
        p.rec.table_ptr = op_index;
        p.rec.row_bytes = (uint32_t)bytes;
        p.rec.n_vocab = kernel_id;
        if (off >= 0) {
            p.off = off;
            p.pad = pad;
            p.bytes = 16;
            p.rec.n_ids = 4;
        }
        p.ev_done = take_event();
        if (p.ev_done && rad_event_record(p.ev_done, s) < 0) {
            Pending q;
            q.ev_done = p.ev_done;
            give_events(q);
            p.ev_done = nullptr;
        }
        if (!p.ev_done && p.off >= 0) rad_stream_sync(s);   /* error path of a diagnostic only */
        push(std::move(p));
        return;
    }
#endif
    RadTensor none{};
    fill(&p.rec, none, numel, meta, host ? kPleFlagHostGather : 0u);
    p.rec.kind = kPleKindColl;
    p.rec.table_ptr = op_index;
    p.rec.row_bytes = (uint32_t)bytes;
    p.rec.n_vocab = kernel_id;
    if (host) {
        p.rec.gather_ms = (float)host_ms;
        push(std::move(p));
        return;
    }
    p.ev_a = pending_a_;
    pending_a_ = nullptr;
    if (p.ev_a) {
        p.ev_b = take_event();
        if (p.ev_b && rad_event_record(p.ev_b, s) < 0) give_events(p);
    }
    if (p.ev_a && p.ev_b) p.rec.flags |= kPleFlagTimed;
    p.ev_done = take_event();
    if (p.ev_done && rad_event_record(p.ev_done, s) < 0) {
        Pending q;
        q.ev_done = p.ev_done;
        give_events(q);
        p.ev_done = nullptr;
        rad_stream_sync(s);   /* error path of a diagnostic only */
    }
    push(std::move(p));
}

void PleTrace::host(const RadTensor& ids, int64_t m_rows, const RadTensor& table,
                    const PleTraceMeta& meta, double host_ms) {
    if (closed_) return;
    Pending p;
    int64_t numel = rad_tensor_numel(&ids);
    if (ids.dtype != RAD_I32) numel = 0;
    const int64_t n = m_rows < numel ? m_rows : numel;
    const int64_t bytes = n * (int64_t)sizeof(int32_t);
    int64_t off = -1, pad = 0;
    uint32_t flags = kPleFlagHostGather;
    if (bytes > 0 && reserve(bytes, nullptr, &off, &pad))
        std::memcpy(ring_mem_ + off, ids.data, (size_t)bytes);
    else if (bytes > 0)
        flags |= kPleFlagDropped;
    fill(&p.rec, table, m_rows, meta, flags);
    p.rec.gather_ms = (float)host_ms;
    if (off >= 0) {
        p.off = off;
        p.bytes = bytes;
        p.pad = pad;
        p.rec.n_ids = (uint32_t)n;
    }
    push(std::move(p));
}

void PleTrace::push(Pending&& p) {
    {
        std::lock_guard<std::mutex> g(mu_);
        if (p.off < 0 && p.bytes == 0) ++in_flight_;   /* a record with no staging still counts */
        q_.push_back(std::move(p));
    }
    cv_work_.notify_one();
}

void PleTrace::writer_main() {
    (void)rad_dev_set(device_);
    for (;;) {
        Pending p;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_work_.wait(lk, [this] { return stop_ || !q_.empty(); });
            if (q_.empty()) {
                if (stop_) break;
                continue;
            }
            p = std::move(q_.front());
            q_.pop_front();
        }
        if (p.ev_done) (void)rad_event_sync(p.ev_done);
        if (p.ev_a && p.ev_b) {
            float ms = -1.0f;
            if (rad_event_elapsed_ms(p.ev_a, p.ev_b, &ms) >= 0) p.rec.gather_ms = ms;
            else p.rec.flags &= ~kPleFlagTimed;
        }
        std::fwrite(&p.rec, sizeof p.rec, 1, f_);
        if (p.off >= 0 && p.bytes > 0) std::fwrite(ring_mem_ + p.off, 1, (size_t)p.bytes, f_);
        bool empty;
        {
            std::lock_guard<std::mutex> g(mu_);
            if (p.off >= 0) ring_.release(p.off, p.bytes, p.pad);
            --in_flight_;
            ++n_records_;
            n_ids_ += p.rec.n_ids;
            n_bytes_ += (int64_t)sizeof p.rec + p.bytes;
            if (p.rec.flags & kPleFlagDropped) ++n_dropped_;
            empty = q_.empty();
        }
        give_events(p);
        cv_space_.notify_all();
        /* A killed process keeps everything written before its last idle moment. */
        if (empty) std::fflush(f_);
    }
    std::fflush(f_);
}

void PleTrace::close() {
    if (closed_) return;
    closed_ = true;
    if (pending_a_) {
        Pending p;
        p.ev_a = pending_a_;
        pending_a_ = nullptr;
        give_events(p);
    }
    {
        std::lock_guard<std::mutex> g(mu_);
        stop_ = true;
    }
    cv_work_.notify_all();
    if (writer_.joinable()) writer_.join();
    if (f_) {
        std::fclose(f_);
        f_ = nullptr;
    }
    if (side_) {
        std::fclose(side_);
        side_ = nullptr;
    }
    for (RadEvent e : free_events_) rad_event_destroy(e);
    free_events_.clear();
    if (ring_mem_) {
        rad_dev_free(ring_mem_, RAD_MEM_HOST_PINNED);
        ring_mem_ = nullptr;
    }
    RAD_INFO("%s: rank %d closed %s: %lld records, %lld row ids, %lld dropped, %s written, "
             "%.1f ms waited for staging", what_, rank_, path_.c_str(), (long long)n_records_,
             (long long)n_ids_, (long long)n_dropped_, humanb(n_bytes_).c_str(), wait_ms_);
}

}  /* namespace rad */
