#include "rad_test.h"
#include "mem/kv.h"
#include "mem/pools.h"
#include "mem/prefix.h"
#include "rad_internal.h"
using namespace rad;
static Config small_config() {
    Config c;
    c.vram_weights_mib = 1;
    c.vram_kv_mib = 1;
    c.gpu_headroom_mib = 1;
    c.host_pool_mib = 0;
    c.max_seqs = 8;
    c.checkpoint_interval = 64;
    c.prefix_cache = true;
    return c;
}

/* Handle 0 is the null group. The builder reserves slot 0 of every handle table so a zero handle
 * means "none", and KVManager indexes its plans by handle, so a real group at index 0 would read
 * as "no group". The sentinel keeps fixtures in the shape the engine produces. */
static KVGroupInfo null_group() { return KVGroupInfo{}; }

/* The handles hybrid_groups() hands out: with the sentinel at 0, the paged group is 1 and the
 * linear one 2. */
enum : int32_t { G_NULL = 0, G_FULL = 1, G_GDN = 2 };

/* A hybrid model in miniature: full attention over 2 layers at a 16-token block, and GDN
 * recurrent state over 4 layers. Small sizes, real geometry. */
static std::vector<KVGroupInfo> hybrid_groups(bool with_linear = true) {
    std::vector<KVGroupInfo> g;
    g.push_back(null_group());
    {
        KVGroupInfo k;
        k.name = "full";
        k.decl.kind = RAD_KV_FULL;
        k.decl.dtype = RAD_BF16;
        k.decl.n_head_kv = 2;
        k.decl.head_dim = 8;
        k.block_size = 16;             /* off the resolved attention kernel, never a constant */
        k.layers = { 0, 1 };
        g.push_back(k);                /* page = 16*2*8*2*2*2 = 2048 B */
    }
    if (with_linear) {
        KVGroupInfo k;
        k.name = "gdn";
        k.decl.kind = RAD_KV_LINEAR;
        k.decl.dtype = RAD_F32;
        k.decl.n_head_kv = 4;
        k.decl.state_dim[0] = 16;
        k.decl.state_dim[1] = 16;
        k.layers = { 2, 3, 4, 5 };
        g.push_back(k);                /* state = 4*16*16*4*4 = 16 KiB */
    }
    return g;
}

/* Pools over plain malloc for both slabs, as every test here builds them. */
static int configure_pools(Pools& p, const Config& c, int64_t capacity = 0) {
    return p.configure(c, capacity, &rad_malloc_allocator(), &rad_malloc_allocator());
}

struct Fixture {
    Pools pools;
    CheckpointStore ck;        /* the engine's snapshot store, in miniature */
    KVManager kv;
    PrefixCache pc;
    Config cfg = small_config();

    Fixture() = default;
    explicit Fixture(bool with_linear, int64_t ckpt_slots = 4) {
        CHECK_OK(build(with_linear, ckpt_slots));
    }

    int build(bool with_linear = true, int64_t ckpt_slots = 4) {
        cfg.checkpoint_slots = with_linear ? ckpt_slots : 0;   /* --checkpoint-slots */
        return build_groups(hybrid_groups(with_linear));
    }
    int build_groups(const std::vector<KVGroupInfo>& groups) {
        int s = configure_pools(pools, cfg);
        if (s < 0) return s;
        s = kv.configure(groups, cfg, pools.kv());
        if (s < 0) return s;
        if (kv.checkpoint_bytes() > 0 && cfg.checkpoint_slots > 0) {
            s = ck.open(kv.checkpoint_bytes(), kv.checkpoint_bytes() * cfg.checkpoint_slots);
            if (s < 0) return s;
            kv.set_checkpoint_store(&ck, 0);
        }
        return pc.configure(cfg, &kv, cfg.checkpoint_interval);
    }
    void add_ensure(uint64_t id, int64_t n_tok) {
        CHECK_OK(kv.add_sequence(id));
        CHECK_OK(kv.ensure(id, n_tok));
    }
    void open_stream(int64_t vram_kv_mib = -1) {
        if (vram_kv_mib >= 0) cfg.vram_kv_mib = vram_kv_mib;
        CHECK_OK(configure_pools(pools, cfg));
        CHECK_OK(kv.alloc_stream(rad_malloc_allocator(), pools.kv()));
        CHECK_OK(kv.carve(pools.kv()));
    }
};

static std::vector<int32_t> tok_run(int32_t base, int n) {
    std::vector<int32_t> v;
    for (int i = 0; i < n; ++i) v.push_back(base + i);
    return v;
}

/* Give the sequence `id` enough blocks for `n_tok` and publish its whole blocks under `tokens`. */
static void publish(Fixture& f, uint64_t id, const std::vector<int32_t>& tokens, int64_t n_tok) {
    CHECK_OK(f.kv.add_sequence(id));
    CHECK_OK(f.kv.ensure(id, (int64_t)tokens.size()));
    std::vector<std::vector<int32_t>> bt;
    for (int32_t g : f.pc.cached_groups()) bt.push_back(f.kv.block_table(id, g));
    CHECK_OK(f.pc.insert(id, tokens, {}, bt, n_tok));
}

/* The chained block hashes of `tokens`, one per block, as the cache computes them. */
static std::vector<BlockHash> chain_of(const std::vector<int32_t>& tokens, int bs = 16) {
    std::vector<BlockHash> hs;
    BlockHash parent;
    for (int b = 0; b + bs <= (int)tokens.size(); b += bs) {
        parent = chain_block_hash(parent, tokens.data() + b, bs, nullptr, 0, b);
        hs.push_back(parent);
    }
    return hs;
}

/* Reserve and commit the checkpoint at `pos` (a multiple of 16) under `hs`; the slot it took. */
static int32_t ckpt_at(Fixture& f, uint64_t session, const std::vector<BlockHash>& hs,
                       int64_t pos) {
    int32_t slot = -1;
    CHECK_OK(f.pc.reserve_checkpoint(session, pos, hs[(size_t)(pos / 16 - 1)], &slot));
    CHECK(slot >= 0);
    f.pc.commit_checkpoint(hs[(size_t)(pos / 16 - 1)]);
    return slot;
}


TEST(probe_hit_is_bounded_and_side_effect_free) {
    Fixture f(false);
    auto p=tok_run(10,64);
    publish(f,1,p,64);
    auto q=p;q.push_back(9999);
    auto before=f.pc.stats();
    int64_t hashed=-1,unshared=-1;bool trunc=true;
    CHECK_EQ(f.pc.probe_hit_tokens(q,{},0,&hashed,&trunc,&unshared),64);
    CHECK_EQ(hashed,4);CHECK(!trunc);CHECK_EQ(unshared,0);
    CHECK_EQ(f.pc.probe_hit_tokens(q,{},2,&hashed,&trunc,&unshared),32);
    CHECK_EQ(hashed,2);CHECK(trunc);CHECK_EQ(unshared,0);
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},0,&hashed,&trunc),48);
    CHECK_EQ(hashed,3);CHECK(!trunc);
    auto cold=tok_run(40000,1000000);
    CHECK_EQ(f.pc.probe_hit_tokens(cold,{},0,&hashed,&trunc,&unshared),0);
    CHECK_EQ(hashed,1);CHECK(!trunc);CHECK_EQ(unshared,0);
    CHECK_EQ(f.pc.stats().lookups,before.lookups);
    CHECK_EQ(f.pc.stats().chain_blocks,before.chain_blocks);
    CHECK_EQ(f.pc.stats().block_hits,before.block_hits);
    CHECK_EQ(f.pc.stats().ckpt_hits,before.ckpt_hits);
    CHECK_EQ(f.pc.size(),4u);
    f.kv.free_sequence(1);
    CHECK_EQ(f.pc.probe_hit_tokens(q,{},0,&hashed,&trunc,&unshared),64);
    CHECK_EQ(unshared,64);
    f.pc.clear();
    CHECK_EQ(f.pc.probe_hit_tokens(q,{},0,&hashed,&trunc,&unshared),0);
    CHECK_EQ(unshared,0);
}
TEST(probe_hybrid_only_counts_held_committed_checkpoints) {
    Fixture f(true,4);
    auto p=tok_run(7000,336);
    publish(f,1,p,320);
    auto h=chain_of(p);
    int64_t hashed=-1,unshared=-1;bool trunc=false;
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},0,&hashed,&trunc,&unshared),0);
    int32_t slot=-1;
    CHECK_OK(f.pc.reserve_checkpoint(1,128,h[7],&slot));
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},0,&hashed,&trunc),0);
    f.pc.commit_checkpoint(h[7]);
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},0,&hashed,&trunc,&unshared),128);
    CHECK_EQ(unshared,0);
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},7,&hashed,&trunc),0);
    CHECK(trunc);
    ckpt_at(f,1,h,256);
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},0,&hashed,&trunc),256);
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},12,&hashed,&trunc),128);
    CHECK(trunc);
    CHECK_EQ(f.pc.probe_hit_tokens(p,{}),f.pc.lookup(p,{}).n_linear_tokens);
    f.kv.free_sequence(1);
    CHECK_EQ(f.pc.probe_hit_tokens(p,{},0,&hashed,&trunc,&unshared),256);
    CHECK_EQ(unshared,256);
}
TEST(probe_does_not_change_lru_or_media_key) {
    Fixture a(false), b(false);
    auto p=tok_run(100,48),q=tok_run(200,48);
    for(auto* f:{&a,&b}){
      publish(*f,1,p,48);publish(*f,2,q,48);
      f->kv.free_sequence(1);f->kv.free_sequence(2);
    }
    auto longp=p;longp.push_back(9);auto longq=q;longq.push_back(9);
    for(int i=0;i<30;++i)CHECK_EQ(a.pc.probe_hit_tokens(longp,{}),48);
    MMContentKey mm{0,16,0x1111};
    CHECK_EQ(a.pc.probe_hit_tokens(longp,{mm}),0);
    CHECK_EQ(a.pc.evict_lru(1),b.pc.evict_lru(1));
    CHECK_EQ(a.pc.probe_hit_tokens(longp,{}),b.pc.probe_hit_tokens(longp,{}));
    CHECK_EQ(a.pc.probe_hit_tokens(longq,{}),b.pc.probe_hit_tokens(longq,{}));
}

RAD_TEST_MAIN()
