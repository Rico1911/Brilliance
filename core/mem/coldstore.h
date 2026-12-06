/* coldstore.h -- where a streamed KV group's blocks live when they are not in the pinned window
 * (Projektmappe/Coder/ARCH-NVME-KV-TIER.md, B04 S1-S3).
 *
 * The pinned mirror is the only memory the resolve's GPU copy can address, and Windows caps what
 * this process may pin (35.99 GiB on the 2x R9700 box). Six 1M contexts need ~60.5 GiB of mirror,
 * so the mirror becomes a window and every block outside it is kept here, byte for byte, in a
 * declared tier order: pageable RAM, the internal NVMe (C:), then the external one (F:).
 *
 * A block is demoted once, when it is full: only full blocks are demoted and a full block is never
 * written again, so there is no read-modify-write and no ordering problem between two demotions.
 * Each record carries a CRC32C; the file backend keeps presence, CRC and reference count in a
 * sidecar index (`<path>.idx`), so has()/get()/drop() mean the same after a restart. A missing or
 * mismatched sidecar makes the store empty, never "all present": a cold start must not hand the
 * engine bytes it never wrote.
 *
 * Refcounts: a block a live sequence still names is pinned in the tier it lives in (acquire); a
 * spill or drop only takes blocks with refs 0. The tier manager (ColdTiers) moves blocks RAM -> C:
 * -> F: by LRU when a tier is full and reads them back in place.
 *
 * Thread safety: one caller (the KV manager's demotion/promotion path) serialises; the classes
 * take no lock between calls and one inside a call.
 */
#pragma once

#include "device/directio.h"

#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rad {

class ColdStore {
public:
    enum class Backend { Off, Ram, File };

    ColdStore() = default;
    ~ColdStore();
    ColdStore(const ColdStore&)            = delete;
    ColdStore& operator=(const ColdStore&) = delete;

    /* Pageable host memory for `blocks` records of `block_bytes`. */
    int open_ram(int64_t block_bytes, int64_t blocks);

    /* A preallocated data file with a 4 KiB record pitch plus its sidecar index. `keep_existing`
     * reopens a store a previous run wrote (the index decides which records exist); a fresh store
     * starts empty. `allow_buffered` lets a volume that refuses O_DIRECT fall back (tests, F:). */
    int open_file(const char* path, int64_t block_bytes, int64_t blocks, bool keep_existing,
                  bool allow_buffered);

    void close();

    bool     enabled() const { return be_ != Backend::Off; }
    Backend  backend() const { return be_; }
    const char* backend_name() const {
        return be_ == Backend::Ram ? "ram" : be_ == Backend::File ? "file" : "off";
    }
    int64_t  block_bytes() const { return block_bytes_; }
    int64_t  blocks() const { return blocks_; }
    int64_t  bytes() const { return block_bytes_ * blocks_; }
    const std::string& path() const { return path_; }

    /* Whether a record was put and not dropped since (RAM: in memory; file: the index). */
    bool has(int64_t id) const;

    /* Copy one record in or out. put() marks it present and sets its reference count to 0; a
     * second put of a present id is refused. get() verifies the CRC (RAD_E_IO on damage) and
     * counts a hit for the tier's LRU. */
    int put(int64_t id, const void* src);
    int get(int64_t id, void* dst);

    /* Forget `id`; refused while a reference is held (RAD_E_STATE). Not an error when absent. */
    int drop(int64_t id);

    /* A block a live sequence names: a spill/drop must leave it alone. */
    int  acquire(int64_t id);
    int  release(int64_t id);
    int32_t refs(int64_t id) const;

    /* File: push the records and the index to the device and wait. */
    int flush();

    int64_t puts() const { return puts_; }
    int64_t gets() const { return gets_; }
    int64_t bytes_in() const { return bytes_in_; }
    int64_t bytes_out() const { return bytes_out_; }
    int64_t crc_failures() const { return crc_failures_; }

    std::string status() const;

private:
    int     check_id(int64_t id) const;
    int     save_index();
    int     load_index();
    int64_t stride() const { return stride_; }

    Backend              be_ = Backend::Off;
    int64_t              block_bytes_ = 0;
    int64_t              blocks_ = 0;
    int64_t              stride_ = 0;
    std::string          path_;
    std::vector<uint8_t> ram_;        /* RAM backend: the records */
    std::vector<uint8_t> present_;    /* one a block, both backends */
    std::vector<uint32_t> crc_;       /* one a block, both backends */
    std::vector<uint32_t> refs_;      /* one a block, both backends */
    std::vector<uint64_t> used_;      /* LRU tick, one a block */
    uint64_t             clock_ = 0;
    bool                 dirty_ = false;
    DirectFile           file_;
    std::unique_ptr<uint8_t[]> bounce_;
    int64_t              bounce_bytes_ = 0;
    mutable std::mutex   mu_;
    int64_t              puts_ = 0, gets_ = 0, bytes_in_ = 0, bytes_out_ = 0;
    int64_t              crc_failures_ = 0;
};

/* The aligned record pitch a file store uses for `block_bytes`. */
int64_t coldstore_stride(int64_t block_bytes);
uint32_t coldstore_crc32c(const void* p, int64_t n);

/* The tier order a demotion walks: pageable RAM up to its byte budget, then C:, then F: (each a
 * ColdStore). Blocks spill by LRU and come back from wherever they are; a tier that cannot be
 * opened is skipped, and the last one that works keeps the store alive. */
class ColdTiers {
public:
    ColdTiers() = default;
    ~ColdTiers();

    /* `ram_bytes` is the hard cap of the RAM tier (0: no RAM tier); `c_path`/`f_path` may be empty
     * to skip a tier. A store opens at least one tier or fails. */
    int open(int64_t block_bytes, int64_t blocks, int64_t ram_bytes, const char* c_path,
             const char* f_path, bool allow_buffered);

    bool    enabled() const { return ram_cap_bytes_ > 0 || c_ != nullptr || f_ != nullptr; }
    int64_t block_bytes() const { return block_bytes_; }
    int64_t blocks() const { return blocks_; }
    int64_t ram_blocks() const { return block_bytes_ > 0 ? ram_cap_bytes_ / block_bytes_ : 0; }

    /* Which tier holds `id` now (0 ram, 1 C:, 2 F:, -1 absent). */
    int tier_of(int64_t id) const;
    bool has(int64_t id) const;

    /* Put into RAM when it has room; otherwise spill the least recently used unreferenced RAM
     * block down one tier and retry. */
    int put(int64_t id, const void* src);
    int get(int64_t id, void* dst);
    int drop(int64_t id);
    int acquire(int64_t id);
    int release(int64_t id);
    int flush();

    /* Bytes per tier (for the startup report) and how many blocks each holds. */
    int64_t tier_bytes(int t) const;
    int64_t tier_blocks_used(int t) const;

    std::string status() const;

private:
    struct RamEntry {
        std::vector<uint8_t> b;
        uint32_t crc = 0;
        int32_t  refs = 0;
        uint64_t used = 0;
    };
    ColdStore* tier(int t) const;
    int64_t    ram_bytes_used() const { return ram_bytes_used_; }
    int        ram_put(int64_t id, const void* src);
    int        ram_get(int64_t id, void* dst);
    int        ram_drop(int64_t id);
    int        ram_ref(int64_t id, int delta);
    int        ram_evict_one();          /* the LRU unreferenced block */
    void       ram_touch(int64_t id);
    int        spill_one(int from);
    int64_t    next_tick() { return ++clock_; }

    std::unique_ptr<ColdStore> c_, f_;
    std::unordered_map<int64_t, RamEntry> ram_;
    std::list<int64_t>                    ram_lru_;    /* front: least recently used */
    std::unordered_map<int64_t, std::list<int64_t>::iterator> ram_pos_;
    int64_t block_bytes_ = 0, blocks_ = 0;
    int64_t ram_cap_bytes_ = 0;
    int64_t ram_bytes_used_ = 0;
    uint64_t clock_ = 0;
    mutable std::mutex mu_;
};

}  /* namespace rad */
