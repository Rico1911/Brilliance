/* coldstore.h -- where a streamed KV group's blocks live when they are not in the pinned window
 * (Projektmappe/Coder/ARCH-NVME-KV-TIER.md, B04 S1-S3).
 *
 * The pinned mirror is the only memory the resolve's GPU copy can address, and Windows caps what
 * this process may pin (35.99 GiB on the 2x R9700 box: the shared budget over the devices it sees,
 * less a GiB). Six 1M contexts need ~60.5 GiB of mirror, so the mirror becomes a window and every
 * block outside it is kept here, byte for byte:
 *
 *   RAM   pageable host memory. Fastest cold tier; the OS may page it, which is why a file tier is
 *         never worse than a full machine, only slower.
 *   File  a preallocated file (C: then F:), one block a record at a 4 KiB aligned stride. Reads
 *         go through the same O_DIRECT reader the weight tier uses (device/directio.h), so the
 *         page cache is not filled with a second copy of the KV.
 *
 * The store is authoritative for the blocks it holds; a block is either in the pinned window or
 * here, never both as truth (ARCH-NVME-KV-TIER.md §3.2). A block is written here once, when it is
 * demoted: only full blocks are demoted, and a full block is never written again, so there is no
 * read-modify-write and no ordering problem between two demotions of one id.
 *
 * Not thread-safe by itself: the caller serialises (the KV manager's demotion path is one thread).
 * The file backend keeps one aligned bounce buffer for misaligned rows.
 */
#pragma once

#include "device/directio.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rad {

class ColdStore {
public:
    enum class Backend { Off, Ram, File };

    ColdStore() = default;
    ~ColdStore();
    ColdStore(const ColdStore&)            = delete;
    ColdStore& operator=(const ColdStore&) = delete;

    /* Pageable host memory for `blocks` records of `block_bytes`. RAD_E_NOMEM when the allocation
     * fails, RAD_E_INVAL for a bad shape. */
    int open_ram(int64_t block_bytes, int64_t blocks);

    /* A preallocated file, one record a 4 KiB-aligned stride, created (truncating a leftover) or
     * reopened when `keep_existing`. `allow_buffered` lets a filesystem that refuses O_DIRECT fall
     * back to the page cache (tests, F: over USB); it is off for the real tiers, where the fallback
     * would be invisible and slow. */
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

    /* Whether `id` was put here and not dropped since. */
    bool has(int64_t id) const;

    /* Copy one record in or out. put() marks it present; a second put of a present id is refused
     * (the demotion path must not overwrite a block that may already be read). */
    int put(int64_t id, const void* src);
    int get(int64_t id, void* dst);

    /* Forget `id`: its block went back to the pool. Not an error when it was absent. */
    int drop(int64_t id);

    /* File: push written records to the device and wait (a demotion that returns before the bytes
     * are durable is a licence to lose KV on a crash, not a correctness bug; flush is for the
     * shutdown path and the tests). */
    int flush();

    int64_t puts() const { return puts_; }
    int64_t gets() const { return gets_; }
    int64_t bytes_in() const { return bytes_in_; }
    int64_t bytes_out() const { return bytes_out_; }

    /* One line for the startup report. */
    std::string status() const;

private:
    int  check_id(int64_t id) const;
    int64_t stride() const { return stride_; }

    Backend           be_ = Backend::Off;
    int64_t           block_bytes_ = 0;
    int64_t           blocks_ = 0;
    int64_t           stride_ = 0;              /* file record pitch (aligned), RAM record pitch */
    std::string       path_;
    std::vector<uint8_t>          ram_;
    std::vector<uint8_t>          present_;
    DirectFile                    file_;
    std::unique_ptr<uint8_t[]>    bounce_;
    int64_t                       bounce_bytes_ = 0;
    mutable std::mutex            mu_;
    int64_t                       puts_ = 0, gets_ = 0, bytes_in_ = 0, bytes_out_ = 0;
};

/* The aligned record pitch a file store uses for `block_bytes`. */
int64_t coldstore_stride(int64_t block_bytes);

}  /* namespace rad */
