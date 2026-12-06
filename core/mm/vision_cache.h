/* vision_cache.h -- bounded, engine-local cache of validated external encoder rows.
 *
 * The sidecar decodes the original image, not the native processor's bf16 patches.
 * The native content key is only a lookup hint: byte equality of the original media
 * and exact encoder geometry are required. No approximate reuse or disk persistence.
 * Owned exclusively by the VisionPump thread; entries never alias request storage.
 */
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cerrno>
#include <limits>
#include <list>
#include <new>
#include <vector>

namespace rad::mm {

inline size_t vision_cache_budget(const char* s) {
    // Opt-in, decimal MiB, 0..1024. Invalid values fail closed.
    if (!s || !*s) return 0;
    for (const char* p = s; *p; ++p) if (*p < '0' || *p > '9') return 0;
    errno = 0;
    char* end = nullptr;
    const unsigned long v = std::strtoul(s, &end, 10);
    if (errno || *end || v > 1024) return 0;
    return (size_t)v * 1024 * 1024;
}

struct VisionCacheKey {
    uint64_t hi, lo;
    int64_t dim, cap;
    int32_t h, w;

    bool operator==(const VisionCacheKey& b) const {
        return hi == b.hi && lo == b.lo && dim == b.dim && cap == b.cap &&
               h == b.h && w == b.w;
    }

    bool valid_rows(size_t n) const {
        if (dim <= 0 || cap <= 0 || h <= 0 || w <= 0) return false;
        const int64_t tokens = (int64_t)h * w;
        return tokens <= cap && (uint64_t)dim <=
                   (std::numeric_limits<size_t>::max)() / sizeof(uint16_t) / (uint64_t)tokens &&
               n == (size_t)tokens * (size_t)dim;
    }
};

class VisionCache {
public:
    struct Stats { uint64_t hits = 0, misses = 0, inserts = 0, evictions = 0, resets = 0; };
    explicit VisionCache(size_t budget) : budget_(budget) {}
    VisionCache(const VisionCache&) = delete;
    VisionCache& operator=(const VisionCache&) = delete;

    size_t budget() const { return budget_; }
    size_t bytes() const { return bytes_; }
    size_t size() const { return entries_.size(); }
    const Stats& stats() const { return stats_; }

    // Worker READY defines an encoder generation. A restart may load changed files.
    void generation(uint64_t epoch) {
        if (epoch == epoch_) return;
        entries_.clear();
        bytes_ = 0;
        epoch_ = epoch;
        ++stats_.resets;
    }

    bool get(const VisionCacheKey& key, const std::vector<uint8_t>& src,
             std::vector<uint16_t>* rows) {
        if (!budget_ || src.empty() || !rows) return false;
        if (!epoch_) { ++stats_.misses; return false; }
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (!(it->key == key) || it->src != src) continue;
            try {
                *rows = it->rows;
            } catch (const std::bad_alloc&) {
                ++stats_.misses;
                return false;
            }
            entries_.splice(entries_.begin(), entries_, it);
            ++stats_.hits;
            return true;
        }
        ++stats_.misses;
        return false;
    }

    bool put(const VisionCacheKey& key, const std::vector<uint8_t>& src,
             const std::vector<uint16_t>& rows) {
        if (!budget_ || !epoch_ || src.empty() || !key.valid_rows(rows.size())) return false;
        // Count both copies (source + BF16 rows) and an allowance for node/allocator metadata.
        // Oversized entries are refused before touching existing entries.
        constexpr size_t overhead = sizeof(Entry) + 128;
        if (budget_ < overhead || src.size() > budget_ - overhead ||
            rows.size() > (budget_ - overhead - src.size()) / sizeof(uint16_t)) return false;
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->key == key && it->src == src) {
                // A differing result is never substituted for the first validated result.
                // This path is normally unreachable with a single owner and get-before-put.
                if (it->rows != rows) {
                    bytes_ -= it->charge;
                    entries_.erase(it);
                    return false;
                }
                entries_.splice(entries_.begin(), entries_, it);
                return true;
            }
        }
        size_t charge = overhead + src.size() + rows.size() * sizeof(uint16_t);
        // Evict before allocating the new entry: no temporary full-cache duplicate.
        while (!entries_.empty() && (bytes_ > budget_ - charge || entries_.size() >= 256)) {
            bytes_ -= entries_.back().charge;
            entries_.pop_back();
            ++stats_.evictions;
        }
        try {
            entries_.push_front(Entry{key, src, rows, charge});
        } catch (const std::bad_alloc&) {
            return false; // Cache allocation must not fail the request.
        }
        bytes_ += charge;
        ++stats_.inserts;
        return true;
    }

private:
    struct Entry {
        VisionCacheKey key;
        std::vector<uint8_t> src;
        std::vector<uint16_t> rows;
        size_t charge;
    };
    size_t budget_, bytes_ = 0;
    uint64_t epoch_ = 0;
    Stats stats_;
    std::list<Entry> entries_;
};

} // namespace rad::mm
