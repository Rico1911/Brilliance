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

/* CRC32C (Castagnoli), reflected, one table built once. */
const uint32_t* crc_table() {
    static const std::vector<uint32_t> t = [] {
        std::vector<uint32_t> v(256);
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0x82F63B78u ^ (c >> 1)) : (c >> 1);
            v[i] = c;
        }
        return v;
    }();
    return t.data();
}

constexpr char kIndexMagic[8] = { 'C', 'S', 'I', 'D', 'X', '1', 0, 0 };
constexpr int32_t kIndexVersion = 1;

std::string index_path(const std::string& data) { return data + ".idx"; }

uint64_t fnv1a(const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
}  /* namespace */

uint32_t coldstore_crc32c(const void* p, int64_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    const uint32_t* t = crc_table();
    uint32_t c = 0xFFFFFFFFu;
    for (int64_t i = 0; i < n; ++i) c = t[(c ^ b[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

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
    try {
        ram_.resize((size_t)(block_bytes * blocks), 0);
        present_.assign((size_t)blocks, 0);
        crc_.assign((size_t)blocks, 0);
        refs_.assign((size_t)blocks, 0);
        used_.assign((size_t)blocks, 0);
    } catch (const std::bad_alloc&) {
        ram_.clear(); present_.clear(); crc_.clear(); refs_.clear(); used_.clear();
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
    if (!keep_existing) flags |= RAD_DIO_TRUNC;
    if (allow_buffered) flags |= RAD_DIO_ALLOW_BUFFERED;
    const int rc = file_.open(path, flags);
    if (rc != RAD_OK) return rc;
    if (!keep_existing) {
        std::unique_ptr<uint8_t[]> zero(new (std::nothrow) uint8_t[(size_t)stride]);
        if (!zero) { file_.close(); return RAD_E_NOMEM; }
        std::memset(zero.get(), 0, (size_t)stride);
        const int zrc = file_.write_at(zero.get(), (blocks - 1) * stride, stride);
        if (zrc != RAD_OK) { file_.close(); return zrc; }
    } else if (file_.size() < blocks * stride) {
        file_.close();
        return RAD_E_IO;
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
    crc_.assign((size_t)blocks, 0);
    refs_.assign((size_t)blocks, 0);
    used_.assign((size_t)blocks, 0);
    puts_ = gets_ = bytes_in_ = bytes_out_ = 0;
    crc_failures_ = 0;
    dirty_ = false;
    if (keep_existing) {
        /* No index means a store nobody wrote (or one that lost its index): empty, never "all
         * present". */
        if (const int irc = load_index(); irc != RAD_OK && irc != RAD_E_NOTFOUND) {
            file_.close();
            be_ = Backend::Off;
            return irc;
        }
    } else {
        present_.assign((size_t)blocks, 0);
        (void)save_index();   /* an empty index, so a crash never resurrects stale bytes */
    }
    return RAD_OK;
}

void ColdStore::close() {
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::File && dirty_) (void)save_index();
    file_.close();
    ram_.clear(); ram_.shrink_to_fit();
    present_.clear(); present_.shrink_to_fit();
    crc_.clear(); crc_.shrink_to_fit();
    refs_.clear(); refs_.shrink_to_fit();
    used_.clear(); used_.shrink_to_fit();
    bounce_.reset();
    bounce_bytes_ = 0;
    be_ = Backend::Off;
    block_bytes_ = blocks_ = stride_ = 0;
    path_.clear();
    dirty_ = false;
}

bool ColdStore::has(int64_t id) const {
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Off || id < 0 || id >= blocks_) return false;
    return present_[(size_t)id] != 0;
}

int32_t ColdStore::refs(int64_t id) const {
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Off || id < 0 || id >= blocks_) return 0;
    return (int32_t)refs_[(size_t)id];
}

int ColdStore::acquire(int64_t id) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Off) return RAD_E_STATE;
    if (!present_[(size_t)id]) return RAD_E_NOTFOUND;
    ++refs_[(size_t)id];
    dirty_ = true;
    return RAD_OK;
}

int ColdStore::release(int64_t id) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Off) return RAD_E_STATE;
    if (!present_[(size_t)id]) return RAD_E_NOTFOUND;
    if (refs_[(size_t)id] == 0) return RAD_E_STATE;
    --refs_[(size_t)id];
    dirty_ = true;
    return RAD_OK;
}

int ColdStore::put(int64_t id, const void* src) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    if (!src) return RAD_E_INVAL;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Off) return RAD_E_STATE;
    if (present_[(size_t)id]) return RAD_E_STATE;
    if (be_ == Backend::Ram) {
        std::memcpy(ram_.data() + (size_t)id * (size_t)block_bytes_, src, (size_t)block_bytes_);
    } else {
        std::memset(bounce_.get(), 0, (size_t)bounce_bytes_);
        std::memcpy(bounce_.get(), src, (size_t)block_bytes_);
        if (const int rc = file_.write_at(bounce_.get(), id * stride_, stride_); rc != RAD_OK)
            return rc;
    }
    present_[(size_t)id] = 1;
    crc_[(size_t)id] = coldstore_crc32c(src, block_bytes_);
    refs_[(size_t)id] = 0;
    used_[(size_t)id] = ++clock_;
    dirty_ = true;
    ++puts_;
    bytes_in_ += block_bytes_;
    return RAD_OK;
}

int ColdStore::get(int64_t id, void* dst) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    if (!dst) return RAD_E_INVAL;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Off) return RAD_E_STATE;
    if (!present_[(size_t)id]) return RAD_E_NOTFOUND;
    const uint32_t want = crc_[(size_t)id];
    if (be_ == Backend::Ram) {
        std::memcpy(dst, ram_.data() + (size_t)id * (size_t)block_bytes_, (size_t)block_bytes_);
    } else {
        if (const int rc = file_.read_at(bounce_.get(), id * stride_, stride_); rc != RAD_OK)
            return rc;
        std::memcpy(dst, bounce_.get(), (size_t)block_bytes_);
    }
    if (coldstore_crc32c(dst, block_bytes_) != want) {
        ++crc_failures_;
        return RAD_E_IO;
    }
    used_[(size_t)id] = ++clock_;
    ++gets_;
    bytes_out_ += block_bytes_;
    return RAD_OK;
}

int ColdStore::drop(int64_t id) {
    if (const int rc = check_id(id); rc != RAD_OK) return rc;
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ == Backend::Off) return RAD_E_STATE;
    if (!present_[(size_t)id]) return RAD_OK;
    if (refs_[(size_t)id] != 0) return RAD_E_STATE;
    present_[(size_t)id] = 0;
    crc_[(size_t)id] = 0;
    used_[(size_t)id] = 0;
    dirty_ = true;
    return RAD_OK;
}

int ColdStore::flush() {
    std::lock_guard<std::mutex> lk(mu_);
    if (be_ != Backend::File) return RAD_OK;
    if (dirty_) {
        if (const int rc = save_index(); rc != RAD_OK) return rc;
    }
#if defined(_WIN32)
    return file_.file().sync() == 0 ? RAD_OK : RAD_E_IO;
#else
    return RAD_OK;
#endif
}

int ColdStore::save_index() {
    const std::string ip = index_path(path_);
    const std::string tmp = ip + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return RAD_E_IO;
    bool ok = std::fwrite(kIndexMagic, 1, 8, f) == 8;
    int32_t version = kIndexVersion;
    int64_t bb = block_bytes_, nb = blocks_, st = stride_;
    uint64_t np = 0;
    for (int64_t i = 0; i < blocks_; ++i) np += present_[(size_t)i] ? 1 : 0;
    ok = ok && std::fwrite(&version, sizeof version, 1, f) == 1;
    ok = ok && std::fwrite(&bb, sizeof bb, 1, f) == 1;
    ok = ok && std::fwrite(&nb, sizeof nb, 1, f) == 1;
    ok = ok && std::fwrite(&st, sizeof st, 1, f) == 1;
    ok = ok && std::fwrite(&np, sizeof np, 1, f) == 1;
    uint64_t h = 1469598103934665603ull;
    for (int64_t i = 0; ok && i < blocks_; ++i) {
        if (!present_[(size_t)i]) continue;
        const int64_t id = i;
        const uint32_t crc = crc_[(size_t)i], rf = refs_[(size_t)i];
        ok = std::fwrite(&id, sizeof id, 1, f) == 1 &&
             std::fwrite(&crc, sizeof crc, 1, f) == 1 &&
             std::fwrite(&rf, sizeof rf, 1, f) == 1;
        h ^= (uint64_t)id; h *= 1099511628211ull;
        h ^= crc;          h *= 1099511628211ull;
        h ^= rf;           h *= 1099511628211ull;
    }
    ok = ok && std::fwrite(&h, sizeof h, 1, f) == 1;
    ok = ok && std::fflush(f) == 0;
    std::fclose(f);
    if (!ok) { std::remove(tmp.c_str()); return RAD_E_IO; }
    std::remove(ip.c_str());
    if (std::rename(tmp.c_str(), ip.c_str()) != 0) { std::remove(tmp.c_str()); return RAD_E_IO; }
    dirty_ = false;
    return RAD_OK;
}

int ColdStore::load_index() {
    const std::string ip = index_path(path_);
    FILE* f = std::fopen(ip.c_str(), "rb");
    if (!f) {
        present_.assign((size_t)blocks_, 0);
        return RAD_E_NOTFOUND;
    }
    char magic[8] = {};
    int32_t version = 0;
    int64_t bb = 0, nb = 0, st = 0;
    uint64_t np = 0;
    bool ok = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, kIndexMagic, 8) == 0 &&
              std::fread(&version, sizeof version, 1, f) == 1 && version == kIndexVersion &&
              std::fread(&bb, sizeof bb, 1, f) == 1 &&
              std::fread(&nb, sizeof nb, 1, f) == 1 &&
              std::fread(&st, sizeof st, 1, f) == 1 &&
              std::fread(&np, sizeof np, 1, f) == 1;
    if (!ok || bb != block_bytes_ || nb != blocks_ || st != stride_ || np > (uint64_t)blocks_) {
        std::fclose(f);
        present_.assign((size_t)blocks_, 0);
        return RAD_E_FORMAT;
    }
    present_.assign((size_t)blocks_, 0);
    uint64_t h = 1469598103934665603ull;
    for (uint64_t k = 0; ok && k < np; ++k) {
        int64_t id = 0;
        uint32_t crc = 0, rf = 0;
        ok = std::fread(&id, sizeof id, 1, f) == 1 && std::fread(&crc, sizeof crc, 1, f) == 1 &&
             std::fread(&rf, sizeof rf, 1, f) == 1 && id >= 0 && id < blocks_ &&
             !present_[(size_t)id];
        if (!ok) break;
        present_[(size_t)id] = 1;
        crc_[(size_t)id] = crc;
        refs_[(size_t)id] = rf;
        used_[(size_t)id] = k + 1;
        h ^= (uint64_t)id; h *= 1099511628211ull;
        h ^= crc;          h *= 1099511628211ull;
        h ^= rf;           h *= 1099511628211ull;
    }
    uint64_t want = 0;
    ok = ok && std::fread(&want, sizeof want, 1, f) == 1 && want == h;
    std::fclose(f);
    if (!ok) {
        present_.assign((size_t)blocks_, 0);
        dirty_ = false;
        return RAD_E_FORMAT;
    }
    clock_ = np;
    dirty_ = false;
    return RAD_OK;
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

/* ---------------------------------------------------------------- ColdTiers */

ColdTiers::~ColdTiers() = default;

int ColdTiers::open(int64_t block_bytes, int64_t blocks, int64_t ram_bytes, const char* c_path,
                    const char* f_path, bool allow_buffered) {
    if (block_bytes <= 0 || blocks <= 0) return RAD_E_INVAL;
    block_bytes_ = block_bytes;
    blocks_ = blocks;
    ram_cap_bytes_ = ram_bytes > 0 ? ram_bytes : 0;
    if (ram_cap_bytes_ > blocks * block_bytes) ram_cap_bytes_ = blocks * block_bytes;
    if (c_path && *c_path) {
        c_ = std::make_unique<ColdStore>();
        if (c_->open_file(c_path, block_bytes, blocks, /*keep_existing=*/false, allow_buffered) !=
            RAD_OK)
            c_.reset();
    }
    if (f_path && *f_path) {
        f_ = std::make_unique<ColdStore>();
        if (f_->open_file(f_path, block_bytes, blocks, /*keep_existing=*/false, allow_buffered) !=
            RAD_OK)
            f_.reset();
    }
    if (!enabled()) {
        block_bytes_ = blocks_ = ram_cap_bytes_ = 0;
        return RAD_E_NOMEM;
    }
    return RAD_OK;
}

ColdStore* ColdTiers::tier(int t) const {
    return t == 1 ? c_.get() : t == 2 ? f_.get() : nullptr;
}

int ColdTiers::tier_of(int64_t id) const {
    if (id < 0 || id >= blocks_) return -1;
    if (ram_.count(id)) return 0;
    if (c_ && c_->has(id)) return 1;
    if (f_ && f_->has(id)) return 2;
    return -1;
}

bool ColdTiers::has(int64_t id) const {
    std::lock_guard<std::mutex> lk(mu_);
    return tier_of(id) >= 0;
}

void ColdTiers::ram_touch(int64_t id) {
    auto p = ram_pos_.find(id);
    if (p == ram_pos_.end()) return;
    ram_lru_.erase(p->second);
    ram_lru_.push_back(id);
    p->second = std::prev(ram_lru_.end());
    ram_[id].used = ++clock_;
}

int ColdTiers::ram_put(int64_t id, const void* src) {
    if (!src || id < 0 || id >= blocks_) return RAD_E_INVAL;
    if (ram_.count(id)) return RAD_E_STATE;
    const int64_t bb = block_bytes_;
    if (ram_bytes_used_ + bb > ram_cap_bytes_) return RAD_E_FULL;
    RamEntry e;
    e.b.assign(static_cast<const uint8_t*>(src), static_cast<const uint8_t*>(src) + bb);
    e.crc = coldstore_crc32c(src, bb);
    e.used = ++clock_;
    try {
        ram_.emplace(id, std::move(e));
    } catch (const std::bad_alloc&) {
        return RAD_E_NOMEM;
    }
    ram_lru_.push_back(id);
    ram_pos_[id] = std::prev(ram_lru_.end());
    ram_bytes_used_ += bb;
    return RAD_OK;
}

int ColdTiers::ram_get(int64_t id, void* dst) {
    auto it = ram_.find(id);
    if (it == ram_.end()) return RAD_E_NOTFOUND;
    if (!dst) return RAD_E_INVAL;
    std::memcpy(dst, it->second.b.data(), (size_t)block_bytes_);
    if (coldstore_crc32c(dst, block_bytes_) != it->second.crc) return RAD_E_IO;
    ram_touch(id);
    return RAD_OK;
}

int ColdTiers::ram_drop(int64_t id) {
    auto it = ram_.find(id);
    if (it == ram_.end()) return RAD_OK;
    if (it->second.refs != 0) return RAD_E_STATE;
    ram_bytes_used_ -= block_bytes_;
    auto p = ram_pos_.find(id);
    if (p != ram_pos_.end()) { ram_lru_.erase(p->second); ram_pos_.erase(p); }
    ram_.erase(it);
    return RAD_OK;
}

int ColdTiers::ram_ref(int64_t id, int delta) {
    auto it = ram_.find(id);
    if (it == ram_.end()) return RAD_E_NOTFOUND;
    if (delta < 0 && it->second.refs == 0) return RAD_E_STATE;
    it->second.refs += delta;
    ram_touch(id);
    return RAD_OK;
}

int ColdTiers::ram_evict_one() {
    /* The LRU block nobody holds, spilled into the first file tier that takes it. */
    for (auto it = ram_lru_.begin(); it != ram_lru_.end(); ++it) {
        const int64_t id = *it;
        auto e = ram_.find(id);
        if (e == ram_.end() || e->second.refs != 0) continue;
        ColdStore* d = c_ ? c_.get() : f_.get();
        if (!d) return RAD_E_FULL;
        if (const int rc = d->put(id, e->second.b.data()); rc != RAD_OK) {
            if (d == c_.get() && f_ && f_->put(id, e->second.b.data()) == RAD_OK) {
                /* fell through to F: */
            } else {
                return rc;
            }
        }
        ram_bytes_used_ -= block_bytes_;
        ram_.erase(e);
        ram_pos_.erase(id);
        ram_lru_.erase(it);
        return RAD_OK;
    }
    return RAD_E_FULL;
}

int ColdTiers::put(int64_t id, const void* src) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!enabled()) return RAD_E_STATE;
    if (tier_of(id) >= 0) return RAD_E_STATE;
    if (ram_cap_bytes_ > 0) {
        int rc = ram_put(id, src);
        if (rc == RAD_OK) return RAD_OK;
        if (rc == RAD_E_FULL) {
            rc = ram_evict_one();
            if (rc == RAD_OK) rc = ram_put(id, src);
            if (rc == RAD_OK) return RAD_OK;
        }
    }
    if (c_) {
        if (const int rc = c_->put(id, src); rc == RAD_OK) return RAD_OK;
    }
    if (f_) return f_->put(id, src);
    return RAD_E_NOMEM;
}

int ColdTiers::get(int64_t id, void* dst) {
    std::lock_guard<std::mutex> lk(mu_);
    const int t = tier_of(id);
    if (t < 0) return RAD_E_NOTFOUND;
    if (t == 0) return ram_get(id, dst);
    return tier(t)->get(id, dst);
}

int ColdTiers::drop(int64_t id) {
    std::lock_guard<std::mutex> lk(mu_);
    const int t = tier_of(id);
    if (t < 0) return RAD_OK;
    if (t == 0) return ram_drop(id);
    return tier(t)->drop(id);
}

int ColdTiers::acquire(int64_t id) {
    std::lock_guard<std::mutex> lk(mu_);
    const int t = tier_of(id);
    if (t < 0) return RAD_E_NOTFOUND;
    return t == 0 ? ram_ref(id, +1) : tier(t)->acquire(id);
}

int ColdTiers::release(int64_t id) {
    std::lock_guard<std::mutex> lk(mu_);
    const int t = tier_of(id);
    if (t < 0) return RAD_E_NOTFOUND;
    return t == 0 ? ram_ref(id, -1) : tier(t)->release(id);
}

int ColdTiers::spill_one(int from) {
    if (from == 0) return ram_evict_one();
    ColdStore* s = tier(from);
    if (!s) return RAD_E_STATE;
    ColdStore* d = from == 1 ? f_.get() : nullptr;
    if (!d) return RAD_E_FULL;
    for (int64_t id = 0; id < blocks_; ++id) {
        if (!s->has(id) || s->refs(id) != 0) continue;
        std::vector<uint8_t> buf((size_t)block_bytes_);
        if (const int rc = s->get(id, buf.data()); rc != RAD_OK) return rc;
        if (const int rc = d->put(id, buf.data()); rc != RAD_OK) return rc;
        return s->drop(id);
    }
    return RAD_E_FULL;
}

int ColdTiers::flush() {
    std::lock_guard<std::mutex> lk(mu_);
    int rc = RAD_OK;
    for (ColdStore* s : { c_.get(), f_.get() })
        if (s) {
            const int r = s->flush();
            if (r != RAD_OK && rc == RAD_OK) rc = r;
        }
    return rc;
}

int64_t ColdTiers::tier_bytes(int t) const {
    if (t == 0) return ram_cap_bytes_;
    const ColdStore* s = tier(t);
    return s ? s->bytes() : 0;
}

int64_t ColdTiers::tier_blocks_used(int t) const {
    if (t == 0) return (int64_t)ram_.size();
    const ColdStore* s = tier(t);
    if (!s) return 0;
    int64_t n = 0;
    for (int64_t i = 0; i < blocks_; ++i) n += s->has(i) ? 1 : 0;
    return n;
}

std::string ColdTiers::status() const {
    std::lock_guard<std::mutex> lk(mu_);
    std::string s;
    if (ram_cap_bytes_ > 0) {
        s = "ram " + std::to_string((long long)ram_.size()) + "/" +
            std::to_string((long long)ram_blocks()) + " blocks";
    }
    for (int t = 1; t < 3; ++t) {
        const ColdStore* x = tier(t);
        if (!x) continue;
        if (!s.empty()) s += "; ";
        s += std::string(t == 1 ? "C: " : "F: ") + std::to_string((long long)tier_blocks_used(t)) +
             " blocks (" + bytes_text(x->bytes()) + ")";
    }
    return s.empty() ? "cold store off" : ("cold store: " + s);
}

}  /* namespace rad */
