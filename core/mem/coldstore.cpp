/* coldstore.cpp -- see coldstore.h. */
#include "mem/coldstore.h"

#include "rad_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rad {

namespace {
std::string bytes_text(int64_t bytes) {
    char b[64];
    if (bytes >= ((int64_t)1 << 30))
        std::snprintf(b, sizeof b, "%.2f GiB", (double)bytes / (double)((int64_t)1 << 30));
    else if (bytes >= ((int64_t)1 << 20))
        std::snprintf(b, sizeof b, "%.1f MiB", (double)bytes / (double)((int64_t)1 << 20));
    else
        std::snprintf(b, sizeof b, "%.1f KiB", (double)bytes / 1024.0);
    return b;
}
}  /* namespace */

int64_t coldstore_stride(int64_t block_bytes) {
    if (block_bytes <= 0) return 0;
    const int64_t a = DirectFile::alignment();
    return (block_bytes + a - 1) / a * a;
}

ColdStore::~ColdStore() { close(); }

int ColdStore::check_id(int64_t id) const {
    if (id < 0 || id >= blocks_) return RAD_E_INVAL;
    return RAD_OK;
}

int ColdStore::open_ram(int64_t block_bytes, int64_t blocks) {
    close();
    if (block_bytes <= 0 || blocks <= 0) return RAD_E_INVAL;
    /* One record a block, no padding: RAM needs no alignment. */
    try {
        ram_.resize((size_t)(block_bytes * blocks), 0);
        present_.assign((size_t)blocks, 0);
    } catch (const std::bad_alloc&) {
        ram_.clear();
        present_.clear();
        return RAD_E_NOMEM;
    }
    be_ = Backend::Ram;
    block_bytes_ = block_bytes;
    blocks_ = blocks;
    stride_ = block_bytes;
    path_.clear();
    return RAD_OK;
}

int ColdStore::open_file(const char* path, int64_t block_bytes, int64_t blocks, bool keep_existing,
                         bool allow_buffered) {
    close();
    if (!path || !*path || block_bytes <= 0 || blocks <= 0) return RAD_E_INVAL;
    const int64_t stride = coldstore_stride(block_bytes);
    if (stride <= 0) return RAD_E_INVAL;
    int flags = RAD_DIO_READ | RAD_DIO_WRITE | RAD_DIO_CREATE;
    if (!keep_existing) flags |= RAD_DIO_TRUNC;   /* a fresh store replaces a leftover byte range */
    if (allow_buffered) flags |= RAD_DIO_ALLOW_BUFFERED;
    const int rc = file_.open(path, flags);
    if (rc != RAD_OK) return rc;
    /* Extend to the full size once: a sparse extent on the file's own blocks, so a demotion never
     * grows the file on its critical path. The last stride is written as zeros, which is also the
     * "block absent" state the store never reads. */
    if (!keep_existing) {
        std::unique_ptr<uint8_t[]> zero(new (std::nothrow) uint8_t[(size_t)stride]);
        if (!zero) { file_.close(); return RAD_E_NOMEM; }
        std::memset(zero.get(), 0, (size_t)stride);
        const int zrc = file_.write_at(zero.get(), (blocks - 1) * stride, stride);
        if (zrc != RAD_OK) { file_.close(); return zrc; }
    } else if (file_.size() < blocks * stride) {
        file_.close();
        return RAD_E_IO;   /* an existing store that lost bytes is not silently reused */
    }
    std::unique_ptr<uint8_t[]> bounce(new (std::nothrow) uint8_t[(size_t)stride]);
    if (!bounce) { file_.close(); return RAD_E_NOMEM; }
    be_ = Backend::File;
    block_bytes_ = block_bytes;
    blocks_ = blocks;
    stride_ = stride;
    path_ = path;
    bounce_ = std::move(bounce);
    bounce_bytes_ = stride;
    puts_ = gets_ = bytes_in_ = bytes_out_ = 0;
    return RAD_OK;
}

void ColdStore::close() {
    std::lock_guard<std::mutex> lk(mu_);
    file_.close();
    ram_.clear();
    ram_.shrink_to_fit();
    present_.clear();
    present_.shrink_to_fit();
    bounce_.reset();
    bounce_bytes_ = 0;
    be_ = Backend::Off;
    block_bytes_ = blocks_ = stride_ = 0;
    path_.clear();
}

bool ColdStore::has(int64_t id) const {
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ != Backend::Ram || id < 0 || id >= blocks_) return false;
    return present_[(size_t)id] != 0;
}

int ColdStore::put(int64_t id, const void* src) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    if (!src) return RAD_E_INVAL;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Ram) {
        if (present_[(size_t)id]) return RAD_E_STATE;
        std::memcpy(ram_.data() + (size_t)id * (size_t)block_bytes_, src, (size_t)block_bytes_);
        present_[(size_t)id] = 1;
    } else if (be_ == Backend::File) {
        /* The stride padding is zeroed so two demotions of the same logical block produce the same
         * bytes on disk (the tests compare records). */
        std::memset(bounce_.get(), 0, (size_t)bounce_bytes_);
        std::memcpy(bounce_.get(), src, (size_t)block_bytes_);
        if (const int rc = file_.write_at(bounce_.get(), id * stride_, stride_); rc != RAD_OK)
            return rc;
    } else {
        return RAD_E_STATE;
    }
    ++puts_;
    bytes_in_ += block_bytes_;
    return RAD_OK;
}

int ColdStore::get(int64_t id, void* dst) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    if (!dst) return RAD_E_INVAL;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Ram) {
        if (!present_[(size_t)id]) return RAD_E_NOTFOUND;
        std::memcpy(dst, ram_.data() + (size_t)id * (size_t)block_bytes_, (size_t)block_bytes_);
    } else if (be_ == Backend::File) {
        if (const int rc = file_.read_at(bounce_.get(), id * stride_, stride_); rc != RAD_OK)
            return rc;
        std::memcpy(dst, bounce_.get(), (size_t)block_bytes_);
    } else {
        return RAD_E_STATE;
    }
    ++gets_;
    bytes_out_ += block_bytes_;
    return RAD_OK;
}

int ColdStore::drop(int64_t id) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Ram) present_[(size_t)id] = 0;
    else if (be_ != Backend::File) return RAD_E_STATE;
    return RAD_OK;
}

int ColdStore::flush() {
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ != Backend::File) return RAD_OK;
#if defined(_WIN32)
    return file_.file().sync() == 0 ? RAD_OK : RAD_E_IO;
#else
    return RAD_OK;
#endif
}

std::string ColdStore::status() const {
    if (be_ == Backend::Off) return "cold store off";
    std::string s = std::string("cold store: ") + backend_name() + ", " +
                    std::to_string((long long)blocks_) + " blocks of " +
                    std::to_string((long long)block_bytes_) + " bytes (" +
                    bytes_text(block_bytes_ * blocks_) + ")";
    if (be_ == Backend::File) s += " at " + path_;
    return s;
}

}  /* namespace rad */
