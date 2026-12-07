#define RAD_ARCH_NO_EXPORTS 1
#include "arch_fakes.h"
#include "../arch/qwen4exp_fp8/qwen4exp_fp8.cpp"
using namespace rad_fake;
using namespace rad::arch;
namespace {
const char* q4_keys[] = {
    "full_attention_interval", "hc_count", "hc_lowrank", "heads_per_ngram",
    "hidden_act", "indexer_budget", "indexer_compress_ratio", "indexer_head_dim",
    "indexer_n_heads", "layer_types", "linear_conv_kernel_dim", "linear_key_head_dim",
    "linear_num_key_heads", "linear_num_value_heads", "linear_value_head_dim",
    "make_ngram_vocab_size_divisible_by",
    "moe_intermediate_size", "mtp_num_hidden_layers", "ngram_size", "ngram_vocab_size_base",
    "num_experts", "num_experts_per_tok", "output_gate_type", "partial_rotary_factor",
    "ple_conv_kernel_size", "ple_embed_dim", "ple_layer_ids", "shared_expert_intermediate_size",
    "split_ngram_parts", "rope_parameters.partial_rotary_factor", "eos_token_id",
};
const char* q4_vals[] = {
    "4", "4", "320", "8",
    "silu", "2048", "4", "128",
    "4",
    "linear_attention linear_attention linear_attention full_attention "
    "linear_attention linear_attention linear_attention full_attention",
    "4", "128",
    "16", "48", "128", "128",
    "640", "1", "3", "20000000",
    "512", "10", "sigmoid", "0.25",
    "4", "2560", "2", "640",
    "128", "0.25", "248044",
};

RadModelMeta qwen4exp_meta() {
    RadModelMeta m{};
    m.arch_id     = "qwen4exp";
    m.name        = "test-q38-flashnext";
    m.quant       = "";
    m.n_layers    = 8;
    m.n_embd      = 2560;
    m.n_head      = 24;
    m.n_head_kv   = 2;
    m.head_dim    = 256;
    m.n_ff        = 640;
    m.n_vocab     = 248320;
    m.n_ctx_train = 262144;
    m.rms_eps     = 1e-6f;
    m.rope_theta  = 1e7f;
    m.rope_scale  = 1.0f;
    m.n_kv        = (int)(sizeof(q4_keys) / sizeof(q4_keys[0]));
    m.kv_key      = q4_keys;
    m.kv_val      = q4_vals;
    return m;
}

RadBuildCtx qwen4exp_ctx(int rank = 0, int world = 1, int64_t max_tok = 64,
                         int64_t max_seqs = 4, int max_spec = 3, int64_t max_ctx = 200000) {
    RadBuildCtx c = build_ctx(rank, world);
    c.max_tok  = max_tok;
    c.max_seqs = max_seqs;
    c.max_spec = max_spec;
    c.max_ctx  = max_ctx;
    return c;
}


MetaKV with_dflash2(MetaKV k) {
    k.set("draft.architectures", "DFlash2DraftModel")
     .set("draft.num_hidden_layers", "2")
     .set("draft.head_dim", "128")
     .set("draft.num_attention_heads", "32")
     .set("draft.num_key_value_heads", "8")
     .set("draft.intermediate_size", "8192")
     .set("draft.rms_norm_eps", "1e-06")
     .set("draft.rope_theta", "10000000")
     .set("draft.vocab_size", "248320")
     .set("draft.dflash_config.target_layer_ids", "1 3 5")
     .set("draft.dflash_config.block_size", "8")
     .set("draft.dflash_config.mask_token_id", "248070")
     .set("draft.dflash_config.selector_rank", "64")
     .set("draft.dflash_config.selector_top_k", "8")
     .set("draft.dflash_config.conv_kernel_size", "2")
     .set("draft.dflash_config.conv_group_size", "16");
    return k;
}
MetaKV q4_small() {
    MetaKV k(qwen4exp_meta());
    k.set("num_experts", "32");
    return k;
}

TEST(replicated_df2_layers_use_complete_geometry_and_replicated_kv) {
    struct EnvGuard {
        std::string old; bool had=false;
        EnvGuard(){if(const char* p=std::getenv("RADIANCE_DF2_REPL")){had=true;old=p;}}
        ~EnvGuard(){_putenv_s("RADIANCE_DF2_REPL",had?old.c_str():"");}
    } guard;
    MetaKV mk=with_dflash2(q4_small());
    mk.set("draft.num_attention_heads","6").set("draft.num_key_value_heads","2")
      .set("draft.intermediate_size","1024").set("draft.use_sliding_window","1")
      .set("draft.sliding_window","2048");
    RadModelMeta meta=*mk.meta();
    meta.n_embd=2048;
    CHECK_EQ(_putenv_s("RADIANCE_DF2_REPL","1"),0);
    for(int rank=0;rank<4;++rank) {
        RadBuilder b;
        auto ctx=qwen4exp_ctx(rank,4,64,4,7,200000);
        REQUIRE_EQ(qwen4exp_fp8::declare(&b,&meta,&ctx),RAD_OK);
        bool found=false;
        for(const auto& kv:b.kv_groups)if(kv.name.find("kv_draft")!=std::string::npos){
            found=true;CHECK(kv.replicated);CHECK_EQ(kv.d.n_head_kv,2LL);
            CHECK_EQ(kv.d.kind,(uint32_t)RAD_KV_WINDOW);
        }
        CHECK(found);
        const auto& g=qwen4exp_fp8::g_model[rad_build_slot(&ctx)].df.g;
        CHECK_EQ(g.n_head,6LL);CHECK_EQ(g.n_head_kv,2LL);
        CHECK_EQ(g.n_ff,1024LL);CHECK_EQ(g.kv_off,0LL);
    }
    CHECK_EQ(_putenv_s("RADIANCE_DF2_REPL","0"),0);
    RadBuilder b;
    auto ctx=qwen4exp_ctx(0,4,64,4,7,200000);
    CHECK_EQ(qwen4exp_fp8::declare(&b,&meta,&ctx),RAD_E_INVAL);
}
TEST(sharded_and_single_rank_geometry_unchanged) {
    MetaKV mk=with_dflash2(q4_small());
    mk.set("draft.num_attention_heads","16").set("draft.num_key_value_heads","2")
      .set("draft.intermediate_size","1024");
    auto meta=mk.meta();
    for(int world:{1,2,4})for(int rank=0;rank<world;++rank){
        Geom trunk{};trunk.world=world;trunk.rank=rank;trunk.n_vocab_all=248320;
        Geom got{};
        REQUIRE_EQ(drafter_geom(got,trunk,meta,"test",true,false),RAD_OK);
        CHECK_EQ(got.n_head,16/world);
        CHECK_EQ(got.n_head_kv,world==4?1:2/world);
        CHECK_EQ(got.n_ff,1024/world);
        CHECK_EQ(got.kv_off,world==4?(rank/2)*128:0);
    }
}

}
RAD_TEST_MAIN()
