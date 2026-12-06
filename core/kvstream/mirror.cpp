/* mirror.cpp -- see mirror.h. */
#include "kvstream/mirror.h"

#include <sys/mman.h>

#include "kvstream/plan.h"
#include "mem/coldstore.h"
#include <memory>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <vector>
#include <cstring>

namespace rad {

namespace {
std::mutex g_stores_mu;
std::vector<KVStreamStore*> g_stores;
}  /* namespace */

namespace {
int64_t ceil_div(int64_t a, int64_t b) { return b > 0 ? (a + b - 1) / b : 0; }

/* Each array starts 8-byte aligned: `ctl`'s counters are read as u64 pairs, and an odd block
 * count or ring depth would misalign the next array. The pool base is RAD_ALIGN_UNIT aligned. */
int64_t align8(int64_t n) { return (n + 7) & ~(int64_t)7; }

/* The maps' one layout, shared by alloc(), init() and kvstream_map_bytes(). */
struct MapLayout {
    int64_t res_bytes = 0, slot_block_bytes = 0, slot_state_bytes = 0, ctl_bytes = 0;
    int64_t win_bytes = 0;
    int64_t res = 0, slot_block = 0, slot_state = 0, win = 0, ctl = 0;
    int64_t bytes = 0;   /* the whole reservation */
};

MapLayout map_layout(int64_t blocks, int64_t slots, int64_t layers) {
    if (layers < 1) layers = 1;
    MapLayout l;
    l.res_bytes        = layers * blocks * (int64_t)sizeof(int32_t);
    l.slot_block_bytes = layers * slots  * (int64_t)sizeof(int32_t);
    l.slot_state_bytes = layers * slots * 2 * (int64_t)sizeof(int32_t);
    l.win_bytes        = layers * blocks * (int64_t)sizeof(int32_t);
    l.ctl_bytes        = 16 * (int64_t)sizeof(int32_t);
    l.res        = 0;                                        /* res, block -> slot, one map a layer */
    l.slot_block = l.res        + align8(l.res_bytes);       /* slot_block, slot -> block */
    l.slot_state = l.slot_block + align8(l.slot_block_bytes);/* slot_state: epoch, heat */
    l.win        = l.slot_state + align8(l.slot_state_bytes);/* win: block -> window row */
    l.ctl        = l.win        + align8(l.win_bytes);      /* ctl, shared by the layers */
    l.bytes      = l.ctl        + align8(l.ctl_bytes);
    return l;
}
}  /* namespace */

/* ---- B04: the window manager behind a streamed mirror -------------------------------------
 *
 * One cold store per layer and group; `win` (block -> window row) is the authority on residency.
 * fetch() is called by the resolve (libref/libavx) for a selected block that is not resident: it
 * takes a free row, or the least recently used one, copies the block in from the cold tier and
 * points `win` at it. demote() copies a full, unreferenced block out and frees its row.
 *
 * Rows are only ever taken from blocks that are not referenced by a running sequence: the
 * reference count lives in the engine's block table (KVManager), which calls pin()/unpin();
 * a block with refs > 0 is never a victim.
 */
struct KVStreamStore::Cold {
    /* The window manager's state for ONE layer. Every layer has its own window map and its own
     * host rows, so row r is a different physical row in each layer; sharing this state (as the
     * first cut did) let one layer allocate and evict another layer's rows. */
    struct Rows {
        std::vector<int64_t> row_block;      /* window row -> block, -1 free */
        std::vector<uint64_t> row_age;
    };
    struct Group {
        int32_t group = -1;
        int64_t blocks = 0, layers = 0, bbytes = 0, row_bytes = 0;
        uint8_t* host = nullptr;             /* [layers][window rows][row_bytes] */
        int64_t host_layer_stride = 0;
        int32_t* win_base = nullptr;         /* [layers][blocks] */
        std::vector<std::unique_ptr<ColdTiers>> tiers;
        std::vector<Rows> rows;              /* one a layer */
        std::vector<int32_t> refs;           /* block -> pins (host side), group-wide */
        /* The blocks of the promotion pass in flight: an eviction may not take them, because the
         * caller has not consumed them yet. Cleared when the pass ends. */
        std::vector<uint8_t> protect;
        /* Blocks a windowed store has written since the last staged pass; their whole-space
         * identity row is stale and cannot serve as the byte reference. */
        std::vector<uint8_t> written;
        int64_t max_block = -1;
        uint64_t clock = 0;                  /* monotonic; per-layer order is what matters */
        int64_t demoted = 0, fresh = 0, adopted = 0, tier_gets = 0;  /* tier movement */
        RadKVCold wire;
        bool probe_pass = false;      /* fetch copies host[block], not the cold tiers */
        bool probe_pending = false;   /* the first decode pass empties the window */
        int64_t fetched = 0;
        std::mutex mu;
    };
    std::vector<std::unique_ptr<Group>> groups;

    static Group* from(void* p) { return static_cast<Group*>(p); }

    /* `win` here is the layer's map in HOST memory. The device resolve cannot call this: its
     * wrapper copies the map back, promotes through fetch_layer() and uploads it again. The
     * reference and AVX plugins call fetch() directly; there the pool is host memory, so the
     * layer is the offset from the group's map base. */
    static int fetch(void* p, int32_t* win, int64_t block, int32_t* out) {
        Group* g = from(p);
        if (!g || !win || !out) return RAD_E_INVAL;
        const int64_t layer = (win - g->win_base) / (g->blocks > 0 ? g->blocks : 1);
        return fetch_layer(g, layer, win, block, out);
    }

    static void set_protect(Group* g, const std::vector<int32_t>& blocks, uint8_t v) {
        if (!g) return;
        std::lock_guard<std::mutex> lk(g->mu);
        for (const int32_t b : blocks)
            if (b >= 0 && (size_t)b < g->protect.size()) g->protect[(size_t)b] = v;
    }

    /* Make a resident selected block the newest row of its layer, so an eviction in the same
     * promotion pass takes an unselected row. Without it a resident selection entry is skipped by
     * fetch_layer and can be the LRU victim of a later miss in the same pass, leaving a hole the
     * resolve then refuses. */
    static void touch(Group* g, int64_t layer, const int32_t* win, int64_t block) {
        if (!g || !win) return;
        std::lock_guard<std::mutex> lk(g->mu);
        if (layer < 0 || layer >= g->layers || block < 0 || block >= g->blocks) return;
        Rows& rows = g->rows[(size_t)layer];
        const int32_t r = win[block];
        if (r >= 0 && (size_t)r < rows.row_block.size() && rows.row_block[(size_t)r] == block)
            rows.row_age[(size_t)r] = ++g->clock;
    }

    static int fetch_layer(Group* g, int64_t layer, int32_t* win, int64_t block,
                           int32_t* out) {
        if (!g || !win || !out) return RAD_E_INVAL;
        std::lock_guard<std::mutex> lk(g->mu);
        if (layer < 0 || layer >= g->layers) return RAD_E_INVAL;
        if (block < 0 || block >= g->blocks) return RAD_E_INVAL;
        Rows& rows = g->rows[(size_t)layer];
        const int32_t have = win[block];
        if (have >= 0 && (size_t)have < rows.row_block.size() &&
            rows.row_block[(size_t)have] == block) {
            *out = have;
            rows.row_age[(size_t)have] = ++g->clock;
            return RAD_OK;
        }
        /* A free row first, then the least recently used unreferenced one IN THIS LAYER. The
         * probe takes the block's own row, which is free while the window is whole. */
        int64_t row = -1;
        if (g->probe_pass) {
            if (block >= (int64_t)rows.row_block.size() ||
                rows.row_block[(size_t)block] >= 0)
                return RAD_E_STATE;
            row = block;
        }
        for (int64_t r = 0; row < 0 && r < (int64_t)rows.row_block.size(); ++r)
            if (rows.row_block[(size_t)r] < 0) { row = r; break; }
        ColdTiers* t = g->probe_pass ? nullptr : g->tiers[(size_t)layer].get();
        if (!g->probe_pass && !t) return RAD_E_STATE;
        if (row < 0) {
            uint64_t best = UINT64_MAX;
            for (int64_t r = 0; r < (int64_t)rows.row_block.size(); ++r) {
                const int64_t b = rows.row_block[(size_t)r];
                if (b < 0 || (b < (int64_t)g->refs.size() && g->refs[(size_t)b] != 0)) continue;
                if ((size_t)b < g->protect.size() && g->protect[(size_t)b]) continue;
                if (rows.row_age[(size_t)r] < best) { best = rows.row_age[(size_t)r]; row = r; }
            }
            if (row < 0) return RAD_E_FULL;
            const int64_t victim = rows.row_block[(size_t)row];
            if (victim >= 0 && (size_t)victim < g->protect.size() && g->protect[(size_t)victim])
                return RAD_E_FULL;   /* the whole window is the pass's working set */
            if (!g->probe_pass) {
                /* Demote the victim before its row is reused: a partial tail block's bytes are
                 * only safe here, where no store for this layer is in flight. A second demotion
                 * replaces the older copy. */
                uint8_t* vrow = g->host + layer * g->host_layer_stride + row * g->row_bytes;
                (void)t->drop(victim);
                if (const int rc = t->put(victim, vrow); rc != RAD_OK) return rc;
                ++g->demoted;
                /* BRILLIANCE_KV_COLD_VERIFY: the tier is the only copy of an evicted block, so a
                 * write/read divergence here is a silent KV corruption. Read it back at once; the
                 * first mismatch names layer, block and row. */
                static const bool verify = std::getenv("BRILLIANCE_KV_COLD_VERIFY") != nullptr;
                if (verify) {
                    std::vector<uint8_t> back((size_t)g->row_bytes);
                    if (t->get(victim, back.data()) != RAD_OK ||
                        std::memcmp(back.data(), vrow, (size_t)g->row_bytes) != 0) {
                        RAD_ERR("kv cold: demotion divergence: layer %lld block %lld row %lld",
                                (long long)layer, (long long)victim, (long long)row);
                        return RAD_E_STATE;
                    }
                }
            }
            win[victim] = -1;   /* the victim is evicted, its copy is in the tier */
            rows.row_block[(size_t)row] = -1;
        }
        if (!g->probe_pass) {
            uint8_t* dst = g->host + layer * g->host_layer_stride + row * g->row_bytes;
            int rc = t->get(block, dst);
            if (rc == RAD_E_NOTFOUND) {
                /* The window never held it. Rows past the window are untouched whole-space rows
                 * (a staged prefill wrote them), so adopt those bytes; anything else is a block
                 * whose first store is this step. */
                if (block >= (int64_t)rows.row_block.size()) {
                    std::memcpy(dst, g->host + layer * g->host_layer_stride +
                                         block * g->row_bytes, (size_t)g->row_bytes);
                    ++g->adopted;
                } else {
                    std::memset(dst, 0, (size_t)g->row_bytes);
                    ++g->fresh;
                }
            } else if (rc != RAD_OK) {
                return rc;
            } else {
                ++g->tier_gets;
                /* BRILLIANCE_KV_COLD_VERIFY: a restored block that no windowed store has touched
                 * must be byte-identical to its whole-space identity row (the staged prefill's
                 * copy). The first mismatch names the block, the row and the first byte. */
                static const bool verify_bytes =
                    std::getenv("BRILLIANCE_KV_COLD_VERIFY") != nullptr;
                if (verify_bytes && block >= (int64_t)rows.row_block.size() &&
                    (size_t)block < g->written.size() && !g->written[(size_t)block]) {
                    const uint8_t* ref = g->host + layer * g->host_layer_stride +
                                         block * g->row_bytes;
                    if (std::memcmp(dst, ref, (size_t)g->row_bytes) != 0) {
                        size_t off = 0;
                        while (off < (size_t)g->row_bytes && dst[off] == ref[off]) ++off;
                        RAD_ERR("kv cold: restoration divergence: layer %lld block %lld row %lld "
                                "first byte %zu written %d max %lld was %02x%02x%02x%02x now "
                                "%02x%02x%02x%02x", (long long)layer, (long long)block,
                                (long long)row, off,
                                (int)((size_t)block < g->written.size() ? g->written[(size_t)block] : 9),
                                (long long)g->max_block, ref[0], ref[1], ref[2], ref[3], dst[0],
                                dst[1], dst[2], dst[3]);
                        return RAD_E_STATE;
                    }
                }
            }
        } else {
            /* The probe validates the map path without a cold copy, so it must not move bytes
             * either: block ids ARE the first rows while the window is whole, and moving one
             * block would overwrite the source row of another. Identity rows instead. */
            if (row != block) return RAD_E_STATE;
            ++g->fetched;
        }
        win[block] = (int32_t)row;
        rows.row_block[(size_t)row] = block;
        rows.row_age[(size_t)row] = ++g->clock;
        *out = (int32_t)row;
        return RAD_OK;
    }
};

int KVStreamStore::cold_open(int64_t ram_bytes, const std::string& c_path,
                             const std::string& f_path) {
    if (ram_bytes <= 0 && c_path.empty() && f_path.empty()) return RAD_E_INVAL;
    cold_ram_ = ram_bytes > 0 ? ram_bytes : 0;
    cold_c_ = c_path;
    cold_f_ = f_path;
    if (!cold_) cold_ = std::make_shared<Cold>();
    return RAD_OK;
}

KVStreamStore* KVStreamStore::find(const RadKVStream* st) {
    if (!st || !st->win) return nullptr;
    std::lock_guard<std::mutex> lk(g_stores_mu);
    for (KVStreamStore* s : g_stores)
        if (s)
            for (const auto& m : s->maps_)
                if (m.win == st->win && m.host == st->host) return s;
    return nullptr;
}

int KVStreamStore::prefetch(RadStream rs, const RadKVStream* st, int64_t layer,
                            const void* sel_dev, const void* nsel_dev, int64_t rows,
                            int64_t pitch) {
    if (!cold_ || !st || !st->win || !sel_dev || !nsel_dev || rows <= 0 || pitch <= 0) return 0;
    Cold::Group* g = nullptr;
    for (auto& up : cold_->groups)
        if (up->win_base == st->win) { g = up.get(); break; }
    if (!g) return RAD_E_NOTFOUND;
    /* The view is the group's base; the map and the host rows are a layer's slice. */
    if (layer < 0 || layer >= g->layers) return RAD_E_INVAL;

    /* A host step (the arch's promotion call, re-run by a recorded pass): the selection comes
     * back once, the layer's map is promoted on a host copy and uploaded again. The copies need
     * pinned memory: a pageable vector is not a valid transfer target and its direction cannot be
     * inferred. */
    const int64_t sel_b = rows * pitch * (int64_t)sizeof(int32_t);
    const int64_t nsel_b = rows * (int64_t)sizeof(int32_t);
    const int64_t win_b = g->blocks * (int64_t)sizeof(int32_t);
    auto* hs = static_cast<int32_t*>(rad_dev_alloc(sel_b, RAD_MEM_HOST_PINNED));
    auto* hn = static_cast<int32_t*>(rad_dev_alloc(nsel_b, RAD_MEM_HOST_PINNED));
    auto* hw = static_cast<int32_t*>(rad_dev_alloc(win_b, RAD_MEM_HOST_PINNED));
    if (!hs || !hn || !hw) {
        if (hs) rad_dev_free(hs, RAD_MEM_HOST_PINNED);
        if (hn) rad_dev_free(hn, RAD_MEM_HOST_PINNED);
        if (hw) rad_dev_free(hw, RAD_MEM_HOST_PINNED);
        return RAD_E_NOMEM;
    }
    int rc = RAD_OK;
    /* The probe empties the window once, BEFORE the readback, so this pass has to promote every
     * block it selects. It is a device memset on the stream; the host never writes the map. */
    if (g->probe_pending) {
        rc = rad_memset_async(g->win_base, 0xff, g->layers * g->blocks * (int64_t)sizeof(int32_t),
                              rs);
        if (rc == RAD_OK) rc = rad_stream_sync(rs);
        if (rc == RAD_OK) {
            std::lock_guard<std::mutex> lk(g->mu);
            for (auto& r : g->rows) {
                std::fill(r.row_block.begin(), r.row_block.end(), (int64_t)-1);
                std::fill(r.row_age.begin(), r.row_age.end(), (uint64_t)0);
            }
            g->probe_pending = false;
            g->fetched = 0;
        }
    }
    if (rc == RAD_OK) rc = rad_memcpy_async(hs, sel_dev, sel_b, rs);
    if (rc == RAD_OK) rc = rad_memcpy_async(hn, nsel_dev, nsel_b, rs);
    if (rc == RAD_OK)
        rc = rad_memcpy_async(hw, g->win_base + layer * g->blocks, win_b, rs);
    if (rc == RAD_OK) rc = rad_stream_sync(rs);
    int64_t promoted = 0;
    /* The pass's whole working set, protected from eviction until it has been consumed. A touch
     * alone is not enough: a later miss in the same pass can still find the touched row the LRU. */
    std::vector<int32_t> protect;
    for (int64_t q = 0; rc == RAD_OK && q < rows; ++q) {
        int64_t n = hn[(size_t)q];
        if (n < 0) n = 0;
        if (n > pitch) n = pitch;
        for (int64_t i = 0; i < n; ++i) {
            const int64_t b = hs[(size_t)(q * pitch + i)];
            if (b < 0 || b >= g->blocks) { rc = RAD_E_INVAL; break; }
            protect.push_back((int32_t)b);
            Cold::touch(g, layer, hw, b);
        }
    }
    if (rc == RAD_OK) {
        std::sort(protect.begin(), protect.end());
        protect.erase(std::unique(protect.begin(), protect.end()), protect.end());
        Cold::set_protect(g, protect, 1);
    }
    for (int64_t q = 0; rc == RAD_OK && q < rows; ++q) {
        int64_t n = hn[(size_t)q];
        if (n < 0) n = 0;
        if (n > pitch) n = pitch;
        for (int64_t i = 0; i < n && rc == RAD_OK; ++i) {
            const int64_t b = hs[(size_t)(q * pitch + i)];
            if (b < 0 || b >= g->blocks) { rc = RAD_E_INVAL; break; }
            if (hw[(size_t)b] >= 0) continue;
            int32_t row = -1;
            /* `hw` is this layer's map in HOST memory: fetch_layer() updates it in place and
             * never dereferences the device map. */
            rc = Cold::fetch_layer(g, layer, hw, b, &row);
            if (rc == RAD_OK) ++promoted;
        }
    }
    if (!protect.empty()) Cold::set_protect(g, protect, 0);
    /* One copy of the whole slice: a map entry is 4 bytes, an uploaded list would be longer. */
    if (rc == RAD_OK)
        rc = rad_memcpy_async(g->win_base + layer * g->blocks, hw, win_b, rs);
    if (rc == RAD_OK) rc = rad_stream_sync(rs);
    rad_dev_free(hs, RAD_MEM_HOST_PINNED);
    rad_dev_free(hn, RAD_MEM_HOST_PINNED);
    rad_dev_free(hw, RAD_MEM_HOST_PINNED);
    if (rc == RAD_OK && promoted > 0)
        RAD_INFO("kv cold: %lld promotions in layer %lld (probe %d, gets %lld, fresh %lld, "
                 "adopted %lld, demoted %lld)", (long long)promoted, (long long)layer,
                 (int)g->probe_pass, (long long)g->tier_gets, (long long)g->fresh,
                 (long long)g->adopted, (long long)g->demoted);
    return rc;
}


int KVStreamStore::promote_write(RadStream rs, const RadKVStream* st, int64_t layer,
                                 const void* slot_dev, int64_t n_tok, int64_t block_size) {
    if (!cold_ || !st || !st->win || !slot_dev || n_tok <= 0 || block_size <= 0) return 0;
    Cold::Group* g = nullptr;
    for (auto& up : cold_->groups)
        if (up->win_base == st->win) { g = up.get(); break; }
    if (!g) return RAD_E_NOTFOUND;
    if (layer < 0 || layer >= g->layers) return RAD_E_INVAL;
    const int64_t slot_b = n_tok * (int64_t)sizeof(int32_t);
    const int64_t win_b = g->blocks * (int64_t)sizeof(int32_t);
    auto* hs = static_cast<int32_t*>(rad_dev_alloc(slot_b, RAD_MEM_HOST_PINNED));
    auto* hw = static_cast<int32_t*>(rad_dev_alloc(win_b, RAD_MEM_HOST_PINNED));
    if (!hs || !hw) {
        if (hs) rad_dev_free(hs, RAD_MEM_HOST_PINNED);
        if (hw) rad_dev_free(hw, RAD_MEM_HOST_PINNED);
        return RAD_E_NOMEM;
    }
    int rc = rad_memcpy_async(hs, slot_dev, slot_b, rs);
    if (rc == RAD_OK)
        rc = rad_memcpy_async(hw, g->win_base + layer * g->blocks, win_b, rs);
    if (rc == RAD_OK) rc = rad_stream_sync(rs);
    int64_t promoted = 0;
    std::vector<int32_t> protect;
    for (int64_t t = 0; rc == RAD_OK && t < n_tok; ++t) {
        const int64_t slot = hs[(size_t)t];
        if (slot < 0) continue;
        const int64_t b = slot / block_size;
        if (b >= g->blocks) continue;
        if (b > g->max_block) g->max_block = b;
        if ((size_t)b < g->written.size()) g->written[(size_t)b] = 1;
        protect.push_back((int32_t)b);
    }
    std::sort(protect.begin(), protect.end());
    protect.erase(std::unique(protect.begin(), protect.end()), protect.end());
    Cold::set_protect(g, protect, 1);
    for (int64_t t = 0; rc == RAD_OK && t < n_tok; ++t) {
        const int64_t slot = hs[(size_t)t];
        if (slot < 0) continue;
        const int64_t b = slot / block_size;
        if (b >= g->blocks) continue;
        if (hw[(size_t)b] >= 0) continue;
        int32_t row = -1;
        rc = Cold::fetch_layer(g, layer, hw, b, &row);
        if (rc == RAD_OK) ++promoted;
    }
    if (!protect.empty()) Cold::set_protect(g, protect, 0);
    if (rc == RAD_OK)
        rc = rad_memcpy_async(g->win_base + layer * g->blocks, hw, win_b, rs);
    if (rc == RAD_OK) rc = rad_stream_sync(rs);
    rad_dev_free(hs, RAD_MEM_HOST_PINNED);
    rad_dev_free(hw, RAD_MEM_HOST_PINNED);
    if (rc == RAD_OK && promoted > 0)
        RAD_INFO("kv cold: %lld write promotions in layer %lld (gets %lld, fresh %lld, "
                 "adopted %lld, demoted %lld)", (long long)promoted, (long long)layer,
                 (long long)g->tier_gets, (long long)g->fresh, (long long)g->adopted,
                 (long long)g->demoted);
    /* 1, not the promotion count: the caller's store must pass `win` even when every block was
     * already resident. */
    return rc == RAD_OK ? 1 : rc;
}

int64_t kvstream_map_bytes(int64_t blocks, int64_t slots, int64_t layers) {
    return map_layout(blocks, slots, layers).bytes;
}

KVStreamStore::~KVStreamStore() {
    if (host_alloc_) release(*host_alloc_);
}

void KVStreamStore::cap(int32_t group, int64_t tokens) {
    if (group < 0) return;
    if ((size_t)group >= resident_tokens_.size()) resident_tokens_.resize((size_t)group + 1, 0);
    resident_tokens_[(size_t)group] = tokens > 0 ? tokens : 0;
}

bool KVStreamStore::windowed(int32_t group) const {
    return group >= 0 && (size_t)group < resident_tokens_.size() &&
           resident_tokens_[(size_t)group] > 0;
}

int64_t KVStreamStore::resident_blocks(const KVGroupPlan& p) const {
    const size_t g = (size_t)p.index;
    if (g >= resident_tokens_.size() || resident_tokens_[g] <= 0 || p.block_size <= 0) return 0;
    return ceil_div(resident_tokens_[g], p.block_size);
}

int64_t KVStreamStore::context_blocks(const KVGroupPlan& p, int64_t max_ctx,
                                      int64_t max_seqs) const {
    return kvstream_id_blocks(p.block_size, max_ctx, max_seqs, host_tokens_);
}

void KVStreamStore::set_map(int32_t group, const Map& m) {
    if (group < 0) return;
    if ((size_t)group >= maps_.size()) maps_.resize((size_t)group + 1);
    maps_[(size_t)group] = m;
}

const KVStreamStore::Map* KVStreamStore::map(int32_t group) const {
    if (group < 0 || (size_t)group >= maps_.size()) return nullptr;
    return &maps_[(size_t)group];
}

const RadKVStream* KVStreamStore::view(const KVGroupPlan* p, int32_t group) const {
    /* A ring that covers the context is never capped, so such a group gets null here. */
    if (!p || !p->streamed() || !windowed(group)) return nullptr;
    const Map* m = map(group);
    return m && m->host && m->res ? m : nullptr;
}

KVStreamCost KVStreamStore::cost(const std::vector<KVGroupPlan>& plans, int64_t max_ctx,
                                 int64_t max_seqs) const {
    KVStreamCost c;
    for (const auto& p : plans) {
        if (!windowed(p.index) || p.zero || p.kind != RAD_KV_FULL) continue;
        const int64_t blocks = context_blocks(p, max_ctx, max_seqs);
        const int64_t slots  = std::min(resident_blocks(p), blocks);
        if (blocks <= 0 || slots <= 0) continue;
        c.host_bytes += blocks * p.bytes_per_block;
        c.map_bytes  += kvstream_map_bytes(blocks, slots, p.n_layers);
        ++c.groups;
    }
    return c;
}

int KVStreamStore::alloc(const std::vector<KVGroupPlan>& plans, int64_t max_ctx, int64_t max_seqs,
                         MemAllocator& host_alloc, Pool& kv_pool) {
    /* B04 test hook: BRILLIANCE_KV_COLD_MIB=<ram MiB>[:C-path[:F-path]] opens a cold window,
     * BRILLIANCE_KV_COLD_PROBE empties it after init so the resolve must promote. */
    if (!cold_) {
        {
            std::lock_guard<std::mutex> lk(g_stores_mu);
            if (std::find(g_stores.begin(), g_stores.end(), this) == g_stores.end())
                g_stores.push_back(this);
        }
        if (const char* e = std::getenv("BRILLIANCE_KV_COLD_MIB")) {
            if (*e) {
                char* end = nullptr;
                const long mib = std::strtol(e, &end, 10);
                std::string c, f;
                const char* cp = std::getenv("BRILLIANCE_KV_COLD_C");
                const char* fp = std::getenv("BRILLIANCE_KV_COLD_F");
                if (cp && *cp) c = cp;
                if (fp && *fp) f = fp;
                static std::atomic<int> n{0};
                const int id = n.fetch_add(1);
                if (!c.empty()) c += ".w" + std::to_string(id);
                if (!f.empty()) f += ".w" + std::to_string(id);
                (void)cold_open(mib > 0 ? (int64_t)mib << 20 : 0, c, f);
            }
        }
        cold_probe(std::getenv("BRILLIANCE_KV_COLD_PROBE") != nullptr);
    }

    /* B04: BRILLIANCE_KV_WINDOW_TOKENS shrinks the window below the whole id space. In blocks,
     * per group, because a block's token count is the group's. */
    int64_t window_tokens = 0;
    if (const char* e = std::getenv("BRILLIANCE_KV_WINDOW_TOKENS")) {
        const long long v = std::strtoll(e, nullptr, 10);
        if (v > 0) window_tokens = (int64_t)v;
    }
    for (const auto& p : plans) {
        if (!windowed(p.index) || p.zero || p.kind != RAD_KV_FULL) continue;
        const int64_t blocks = context_blocks(p, max_ctx, max_seqs);
        const int64_t slots  = std::min(resident_blocks(p), blocks);
        if (blocks <= 0 || slots <= 0) continue;

        Map m;
        m.slots             = slots;
        m.block_bytes       = p.layer_bytes_per_block();
        m.host_layer_stride = blocks * m.block_bytes;
        m.host_bytes        = blocks * p.bytes_per_block;
        m.host = static_cast<uint8_t*>(host_alloc.alloc(m.host_bytes, RAD_MEM_HOST_MAPPED));
        if (!m.host) {
            RAD_ERR("KV group '%s': the host mirror of %s (%lld blocks of %s) could not be "
                    "allocated", p.name.c_str(), humanb(m.host_bytes).c_str(), (long long)blocks,
                    humanb(p.bytes_per_block).c_str());
            release(host_alloc);
            return RAD_E_NOMEM;
        }
        /* A block nothing has written is still copied in on a miss, so its bytes must be defined. */
        std::memset(m.host, 0, (size_t)m.host_bytes);

        /* One reservation for all of the group's maps, from the KV pool so its report names them. */
        const int64_t layers = p.n_layers > 0 ? p.n_layers : 1;
        const MapLayout lay  = map_layout(blocks, slots, layers);
        const int64_t map_bytes = lay.bytes;
        std::string what = "kv_stream_maps:" + p.name;
        char* at = static_cast<char*>(kv_pool.reserve(what, map_bytes, RAD_ALIGN_UNIT, nullptr));
        if (!at) {
            RAD_ERR("KV group '%s': its residency map and ring bookkeeping (%s) did not fit the "
                    "KV pool", p.name.c_str(), humanb(map_bytes).c_str());
            host_alloc.free(m.host, RAD_MEM_HOST_MAPPED);
            release(host_alloc);
            return RAD_E_NOMEM;
        }
        /* Residency is per layer, because the resolve copies one layer's block: a group-wide map
         * would call a block resident in a layer whose bytes were never copied. The control
         * block is the group's. */
        m.res        = reinterpret_cast<int32_t*>(at + lay.res);
        m.slot_block = reinterpret_cast<int32_t*>(at + lay.slot_block);
        m.slot_state = reinterpret_cast<int32_t*>(at + lay.slot_state);
        m.win        = reinterpret_cast<int32_t*>(at + lay.win);
        m.ctl        = reinterpret_cast<int32_t*>(at + lay.ctl);
        /* B04: the logical id space and the pinned window are separate. Until the window manager
         * shrinks the window, every block is resident and `win` is the identity. */
        m.blocks        = blocks;
        const int64_t wb = window_tokens > 0 && p.block_size > 0 ? window_tokens / p.block_size : 0;
        m.window_blocks = wb > 0 && wb < blocks ? wb : blocks;
        if (m.window_blocks < blocks)
            RAD_INFO("kv cold: '%s' window %lld of %lld blocks (%lld tokens of the id space)",
                     p.name.c_str(), (long long)m.window_blocks, (long long)blocks,
                     (long long)window_tokens);
        m.host_bytes    = blocks * p.bytes_per_block;
        host_alloc_  = &host_alloc;
        set_map(p.index, m);
        if (cold_) {
            auto g = std::make_unique<Cold::Group>();
            g->group = p.index;
            g->blocks = blocks;
            g->layers = layers;
            g->bbytes = m.block_bytes;
            g->row_bytes = m.block_bytes;
            g->host = m.host;
            g->host_layer_stride = m.host_layer_stride;
            g->win_base = m.win;
            g->rows.resize((size_t)layers);
            for (auto& r : g->rows) {
                r.row_block.resize((size_t)m.window_blocks);
                r.row_age.resize((size_t)m.window_blocks);
                /* init() uploads win[i] = i for the window, so the rows are OWNED from the start:
                 * marking them free let the first promotion of a block past the window overwrite
                 * the identity row of a block below it without clearing that block's win entry. */
                for (int64_t i = 0; i < m.window_blocks; ++i) {
                    r.row_block[(size_t)i] = i;
                    r.row_age[(size_t)i] = (uint64_t)(i + 1);
                }
            }
            g->clock = (uint64_t)m.window_blocks;
            g->refs.assign((size_t)blocks, 0);
            g->protect.assign((size_t)blocks, 0);
            g->written.assign((size_t)blocks, 0);
            g->tiers.resize((size_t)layers);
            bool tiers_ok = true;
            for (int64_t l = 0; l < layers && tiers_ok; ++l) {
                auto t = std::make_unique<ColdTiers>();
                const std::string c = cold_c_.empty() ? std::string() : cold_c_ + ".l" + std::to_string(l);
                const std::string f = cold_f_.empty() ? std::string() : cold_f_ + ".l" + std::to_string(l);
                const int rc = t->open(m.block_bytes, blocks, cold_ram_, c.empty() ? nullptr : c.c_str(),
                                       f.empty() ? nullptr : f.c_str(), /*allow_buffered=*/false);
                if (rc != RAD_OK) { tiers_ok = false; break; }
                g->tiers[(size_t)l] = std::move(t);
            }
            if (tiers_ok) {
                g->probe_pass = cold_probe_;
                g->probe_pending = cold_probe_;
                g->wire.ctx = g.get();
                g->wire.fetch = &Cold::fetch;
                m.cold = &g->wire;
                cold_->groups.push_back(std::move(g));
            } else {
                RAD_WARN("KV group '%s': the cold store could not be opened; it stays a "
                         "whole-space mirror", p.name.c_str());
                m.cold = nullptr;
            }
        }
    }
    return RAD_OK;
}

int KVStreamStore::init(const std::vector<KVGroupPlan>& plans, RadStream s) {
    if (!s) {
        RAD_ERR("kv streaming: the maps must be filled on a stream, and none was given");
        return RAD_E_INVAL;
    }
    for (const auto& p : plans) {
        const Map* m = map(p.index);
        if (!m || !m->host || !m->res) continue;
        /* The state a resolve expects (libref/ref_kvstream.cpp): both maps -1, slot state and
         * control block 0. Every block starts absent. */
        const MapLayout lay = map_layout((int64_t)p.n_blocks, m->slots,
                                         p.n_layers > 0 ? p.n_layers : 1);
        int rc = RAD_OK;
        rc = rad_memset_async(m->res, 0xff, lay.res_bytes, s);
        if (rc == RAD_OK) rc = rad_memset_async(m->slot_block, 0xff, lay.slot_block_bytes, s);
        if (rc == RAD_OK) rc = rad_memset_async(m->slot_state, 0, lay.slot_state_bytes, s);
        if (rc == RAD_OK) rc = rad_memset_async(m->ctl, 0, lay.ctl_bytes, s);
        /* B04: `win[b] = b` until the window manager demotes a block. A host iota through the
         * stream; bring-up only, one copy a layer. */
        if (rc == RAD_OK && m->win) {
            const int64_t blocks = m->blocks;
            std::vector<int32_t> id((size_t)blocks);
            for (int64_t i = 0; i < blocks; ++i) id[(size_t)i] = (int32_t)(i < m->window_blocks ? i : -1);
            for (int64_t l = 0; l < (p.n_layers > 0 ? p.n_layers : 1) && rc == RAD_OK; ++l)
                rc = rad_memcpy_async(m->win + l * blocks, id.data(),
                                      blocks * (int64_t)sizeof(int32_t), s);
        }
        if (rc != RAD_OK) {
            RAD_ERR("KV group '%s': the residency map could not be initialised: %s",
                    p.name.c_str(), rad_dev_last_error());
            return rc;
        }
    }
    /* The probe is armed at alloc and runs on the first decode promotion: emptying the window at
     * bring-up disturbed the prefill staging path. */
    return RAD_OK;
}

void KVStreamStore::release(MemAllocator& host_alloc) {
    if (cold_) {
        int64_t fetched = 0, rows = 0, demoted = 0, fresh = 0, adopted = 0, gets = 0;
        for (auto& up : cold_->groups) {
            fetched += up->fetched;
            demoted += up->demoted;
            fresh   += up->fresh;
            adopted += up->adopted;
            gets    += up->tier_gets;
            for (const auto& r : up->rows) rows += (int64_t)r.row_block.size();
        }
        if (rows > 0)
            RAD_INFO("kv cold: %lld window promotions through %lld rows (tier gets %lld, demoted %lld, "
                     "fresh %lld, adopted %lld)", (long long)fetched, (long long)rows,
                     (long long)gets, (long long)demoted, (long long)fresh, (long long)adopted);
    }
    {
        std::lock_guard<std::mutex> lk(g_stores_mu);
        g_stores.erase(std::remove(g_stores.begin(), g_stores.end(), this), g_stores.end());
    }
    for (auto& m : maps_) {
        if (!m.host) continue;
        host_alloc.free(m.host, RAD_MEM_HOST_MAPPED);
        /* Cleared, so a second call is a no-op. */
        m = Map{};
    }
    host_alloc_ = nullptr;
}

KVStreamStats KVStreamStore::stats(const std::vector<KVGroupPlan>& plans) const {
    KVStreamStats st;
    st.misses   = (int64_t)misses_.load(std::memory_order_relaxed);
    st.bytes_in = (int64_t)bytes_in_.load(std::memory_order_relaxed);
    for (const auto& p : plans)
        if (p.streamed()) st.resident_blocks += p.pool_blocks();
    return st;
}

}  /* namespace rad */
