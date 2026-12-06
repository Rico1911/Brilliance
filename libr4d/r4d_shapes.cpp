/* r4d_shapes.cpp -- libr4d RadShapeFn hooks.
 * Shared host implementation lives in kernelcommon/rad_gpu_shapes.h. */

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "r4d_plugin.h"
#include "rad_sample.h"
#include "rad_kv_fp8.h"

#define RAD_SHAPES_PFX    r4d
#define RAD_SHAPES_UPFX   R4D
#define RAD_SHAPES_IS_R4D 1

#include "rad_gpu_shapes.h"

/* Brilliance: libr4d's own shape hooks (the Hy4-flash port), using the helpers above. */
#define R4D_PICK RAD_SHAPE_PICK
/* ---- Hy4-flash's small ops (r4d_ihc_bf16.hip, r4d_mla_kv_bf16.hip, r4d_engram_bf16.hip). Each is
 * libref's description (ref_shapes.cpp) of the same op; the divergence check of rad-kbench reports
 * a difference. */
extern "C" int r4d_shape_ihc_pre(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), n = pi(p, n_p, "n"), hc = pi(p, n_p, "hc"),
                  rows = pi(p, n_p, "rows");
    if (hc < 1 || (rows != hc && rows != 2 * hc)) return RAD_E_UNSUPPORTED;
    const bool post = rows == 2 * hc;
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc l[] = { opd(D, M, hc * n), opd((uint32_t)RAD_F32, rows, hc * n),
        opd((uint32_t)RAD_F32, post ? 2 : 1), opd((uint32_t)RAD_F32, rows), opd(D, M, n),
        post ? opd((uint32_t)RAD_F32, M, hc) : opd_none() };
    R4D_PICK(l);
}
extern "C" int r4d_shape_ihc_post(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), n = pi(p, n_p, "n"), hc = pi(p, n_p, "hc");
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc l[] = { opd(D, M, n), opd((uint32_t)RAD_F32, M, hc), opd(D, M, hc * n) };
    R4D_PICK(l);
}
/* rmsnorm_ihc_junction and its all-reduce twin: every optional operand described (the add form,
 * `y` and `x` stored), the next connection's only with `tail` (default 1). */
extern "C" int r4d_shape_rmsnorm_ihc_junction(const RadParam* p, int n_p, int operand,
                                              RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), n = pi(p, n_p, "n"), hc = pi(p, n_p, "hc"),
                  rows = pi(p, n_p, "rows"), tail = pi(p, n_p, "tail", 1);
    if (hc < 1 || (tail && rows != hc && rows != 2 * hc)) return RAD_E_UNSUPPORTED;
    const bool post = rows == 2 * hc;
    const bool codes = pi(p, n_p, "group", 0) == R4D_I8_GROUP;   /* G-3b: xq, xs described */
    const uint32_t D = dt_act(p, n_p, "dtype"), F = (uint32_t)RAD_F32;
    const RadOpdDesc l[] = { opd(D, M, n), opd(D, M, n), opd(F, n), opd(F, M, hc), opd(D, M, hc * n),
        tail ? opd(F, rows, hc * n) : opd_none(), tail ? opd(F, post ? 2 : 1) : opd_none(),
        tail ? opd(F, rows) : opd_none(), tail ? opd(F, n) : opd_none(),
        tail ? opd(D, M, n) : opd_none(), opd(D, M, n), tail ? opd(D, M, n) : opd_none(),
        tail && codes ? opd((uint32_t)RAD_I8, M, n) : opd_none(),
        tail && codes ? opd((uint32_t)RAD_F32, M, n / R4D_I8_GROUP) : opd_none() };
    R4D_PICK(l);
}
extern "C" int r4d_shape_gate_mul(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), n = pi(p, n_p, "n");
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc l[] = { opd(D, M, n), opd(D, M, n), opd(D, M, n) };
    R4D_PICK(l);
}
extern "C" int r4d_shape_mla_project_kv(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), kd = pi(p, n_p, "k_dim"),
                  vd = pi(p, n_p, "v_dim"), l = pi(p, n_p, "latent_dim");
    const char* mode = rad_param_gets(p, n_p, "mode", "");
    const bool absorb = !std::strcmp(mode, "absorb");
    if (!absorb && std::strcmp(mode, "expand")) return RAD_E_UNSUPPORTED;
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc d[] = { opd(D, M, h, absorb ? kd : l), opd(D, h * (kd + vd), l),
        opd(D, M, h, absorb ? l : vd) };
    R4D_PICK(d);
}
extern "C" int r4d_shape_mla_expand_gate(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), kd = pi(p, n_p, "k_dim"),
                  vd = pi(p, n_p, "v_dim"), l = pi(p, n_p, "latent_dim");
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc d[] = { opd(D, M, h, l), opd(D, h * (kd + vd), l), opd(D, M, h * vd),
        opd(D, M, h, vd) };
    R4D_PICK(d);
}
extern "C" int r4d_shape_mla_expand_gate_had_quant_i8g(const RadParam* p, int n_p, int operand,
                                                       RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), kd = pi(p, n_p, "k_dim"),
                  vd = pi(p, n_p, "v_dim"), l = pi(p, n_p, "latent_dim"),
                  g = pi(p, n_p, "group", R4D_I8_GROUP);
    const uint32_t D = dt_act(p, n_p, "dtype");
    if (g != R4D_I8_GROUP || (h * vd) % g) return RAD_E_UNSUPPORTED;
    const RadOpdDesc d[] = { opd(D, M, h, l), opd(D, h * (kd + vd), l), opd(D, M, h * vd),
        opd((uint32_t)RAD_I8, M, h * vd), opd((uint32_t)RAD_F32, M, h * vd / g), opd(D, M, h * vd) };
    R4D_PICK(d);
}
extern "C" int r4d_shape_mla_kv_split(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), kd = pi(p, n_p, "k_dim"),
                  vd = pi(p, n_p, "v_dim"), r = pi(p, n_p, "rope_dim");
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc l[] = { opd(D, M, h * (kd + vd)), opd(D, M, r), opd(D, M, h, kd + r),
        opd(D, M, h, vd) };
    R4D_PICK(l);
}
/* libref's description (ref_dfly_sel_shape): pos below 2 * ratio, so a drawn table never needs more
 * than blocks_in + 1 entries; `count` described. */
extern "C" int r4d_shape_dfly_sel(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), blocks = pi(p, n_p, "blocks"), bin = pi(p, n_p, "blocks_in"),
                  ratio = pi(p, n_p, "ratio");
    if (M <= 0 || blocks <= 0 || bin <= 0 || ratio <= 0 || blocks < bin + 2) return RAD_E_UNSUPPORTED;
    const int64_t S = std::max<int64_t>(1, std::min<int64_t>(pi(p, n_p, "seqs", 1), M));
    const RadOpdDesc l[] = {
        opd_idx(M, bin, S * blocks),                  /* sel -- page ids, by trunk row */
        opd_idx(M, 0, bin + 1),                       /* nsel -- 0 .. blocks_in */
        opd_idx(S, 0, M),                             /* src -- trunk rows */
        opd_idx(S, blocks, S * blocks),               /* bt -- page ids */
        opd_idx(M, 0, 2 * ratio),                     /* pos */
        opd_idx(S + 1, 0, 0, -1, RAD_OPD_F_IDX_CU),   /* cu */
        opd((uint32_t)RAD_I32, M, blocks),
        opd((uint32_t)RAD_I32, M),
        opd((uint32_t)RAD_I32, M),
    };
    R4D_PICK(l);
}
/* One sequence, a decode step as for ngram_ids: warm state read at the deepest offset. Token ids are
 * drawn below `map_size`; the multipliers are the constant 1000003 so a draw cannot wrap. */
extern "C" int r4d_shape_engram_ids(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), heads = pi(p, n_p, "heads"), ngram = pi(p, n_p, "ngram"),
                  msize = pi(p, n_p, "map_size");
    if (ngram < 2 || ngram > 8 || heads < 1 || heads % (ngram - 1) || msize < 1)
        return RAD_E_UNSUPPORTED;
    const int64_t ctx = ngram - 1, depth = ctx - 1 + M;
    auto idx64 = [](int64_t n, int64_t max, int64_t konst) {
        RadOpdDesc d = opd((uint32_t)RAD_I64, n);
        d.fill = RAD_FILL_INDEX;
        d.idx_max = max;
        d.idx_const = konst;
        return d;
    };
    const RadOpdDesc l[] = { opd_idx(M, 0, msize), opd_idx(1, depth, msize),
        opd_idx(2, 0, M, -1, RAD_OPD_F_IDX_CU), opd_idx(M, 0, 0, 1 << 20),
        opd_idx(msize, 0, 1000), idx64(ngram, 0, 1000003), idx64(heads, 0, 997),
        idx64(heads, 0, -1), opd_idx(1, 0, 0, M), opd_none(), opd((uint32_t)RAD_I32, M, heads),
        opd((uint32_t)RAD_I32, M), opd_none() };
    R4D_PICK(l);
}
extern "C" int r4d_shape_engram_norm(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), H = pi(p, n_p, "heads"), n = pi(p, n_p, "n");
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc l[] = { opd(D, M, H * n), opd(D, H * n), opd(D, M, H * n) };
    R4D_PICK(l);
}
extern "C" int r4d_shape_engram_gate(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), n = pi(p, n_p, "n"), hc = pi(p, n_p, "hc");
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc l[] = { opd(D, M, hc * n), opd(D, M, n), opd_idx(M, 0, 0, 1), opd(D, hc * n),
        opd(D, hc * n), opd(D, n), opd(D, hc * n), opd(D, M, hc * n) };
    R4D_PICK(l);
}
extern "C" int r4d_shape_dsa_query_i8(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), n = pi(p, n_p, "n");
    const RadOpdDesc l[] = { opd((uint32_t)RAD_BF16, M, n), opd((uint32_t)RAD_I8, M, n),
                             opd((uint32_t)RAD_F32, M, 1) };
    R4D_PICK(l);
}
/* mla_attn_paged_sink: mla_attn_paged's operands (one sequence whose context is its query, or
 * `ctx`) with the sinks, an f32 weight, in the gate's place. */
extern "C" int r4d_shape_mla_attn_paged_sink(const RadParam* p, int n_p, int operand,
                                             RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), L = pi(p, n_p, "latent_dim"),
                  R = pi(p, n_p, "rope_dim"), bs = pi(p, n_p, "block_size");
    if (M <= 0 || h <= 0 || L <= 0 || R <= 0 || bs <= 0) return RAD_E_UNSUPPORTED;
    int64_t ctx = pi(p, n_p, "ctx", 0);
    if (ctx < M) ctx = M;
    const int64_t blocks = (ctx + bs - 1) / bs;
    const RadOpdDesc list[] = { opd((uint32_t)RAD_BF16, M, h, L),
                                opd((uint32_t)RAD_BF16, M, h, R),
                                opd((uint32_t)RAD_BF16, blocks, 1, bs, L + R),
                                opd_idx(1, blocks, blocks),
                                opd_idx(1, 0, 0, ctx),
                                opd_idx(2, 0, M + 1, -1, (uint32_t)RAD_OPD_F_IDX_CU),
                                opd((uint32_t)RAD_F32, h),
                                opd((uint32_t)RAD_BF16, M, h, L) };
    R4D_PICK(list);
}
/* mla_attn_sel_sink: mla_attn's per-row tables with the rotary query and the sinks. */
extern "C" int r4d_shape_mla_attn_sel_sink(const RadParam* p, int n_p, int operand,
                                           RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), L = pi(p, n_p, "latent_dim"),
                  R = pi(p, n_p, "rope_dim"), B = pi(p, n_p, "blocks"),
                  bs = pi(p, n_p, "block_size"), pages = std::max((int64_t)2, B * M);
    if (M <= 0 || h <= 0 || L <= 0 || R <= 0 || B <= 0 || bs <= 0) return RAD_E_UNSUPPORTED;
    const RadOpdDesc list[] = { opd((uint32_t)RAD_BF16, M, h, L),
                                opd((uint32_t)RAD_BF16, M, h, R),
                                opd((uint32_t)RAD_BF16, pages, 1, bs, L + R),
                                opd_idx(M, B, pages),
                                opd_idx(M, 0, 0, B * bs),
                                opd((uint32_t)RAD_F32, h),
                                opd((uint32_t)RAD_BF16, M, h, L) };
    R4D_PICK(list);
}
/* attn_kv_sink -- one sequence of M query rows over N >= M keys, as libref describes it. */
extern "C" int r4d_shape_attn_kv_sink(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), N = pi(p, n_p, "N"), h = pi(p, n_p, "heads"),
                  d = pi(p, n_p, "head_dim");
    if (M <= 0 || h <= 0 || d <= 0 || N < M) return RAD_E_UNSUPPORTED;
    const RadOpdDesc l[] = {
        opd((uint32_t)RAD_BF16, M, h, d),
        opd((uint32_t)RAD_BF16, N, h, d),
        opd((uint32_t)RAD_BF16, N, h, d),
        opd_idx(2, 0, M, -1, (uint32_t)RAD_OPD_F_IDX_CU),
        opd_idx(2, 0, N, -1, (uint32_t)RAD_OPD_F_IDX_CU),
        opd((uint32_t)RAD_F32, h),
        opd((uint32_t)RAD_BF16, M, h, d),
    };
    R4D_PICK(l);
}
/* moe_gather_inv writing the sum's rotated int8 codes as well (K-19): its `y` is still the row it
 * sums, and the shared arm's two slots hold the codes' pair -- the codes one int8 a column, and
 * their scales one f32 a `group`-wide block (`group`: 128, or 256 for an IQ8R trunk). The linear
 * that reads the sum reads them in place of its own quantiser's output, so they are the same
 * [M, n] and [M, n/group] a quantiser op declares. */
extern "C" int r4d_shape_moe_gather_inv_i8g(const RadParam* p, int n_p, int operand,
                                            RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), n = pi(p, n_p, "n");
    const int64_t k = pi(p, n_p, "top_k"), g = pi(p, n_p, "group");
    if (M <= 0 || n <= 0 || k <= 0 || g <= 0 || n % g != 0) return RAD_E_UNSUPPORTED;
    /* The entry point's band (r4d_rad_moe_gather_inv_i8g, r4d_moe.hip): the codes need a whole
     * 256-column wave live, the sixteen-slot form needs top_k = 16, and the scale is written once a
     * `group`-wide block, which is 128 or 256 wide. */
    if (n % 256 != 0 || k != 16 || (g != 128 && g != 256)) return RAD_E_UNSUPPORTED;
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc l[] = {
        opd(D, M * k, n),
        opd(D, M, k),
        /* Distinct, as in the plain form: the table holds distinct rows of `y_expert`. */
        opd_idx(M * k, 0, M * k, -1, (uint32_t)RAD_OPD_F_IDX_UNIQUE),
        opd((uint32_t)RAD_I8, M, n),
        opd((uint32_t)RAD_F32, M, n / g),
        opd(D, M, n),
    };
    R4D_PICK(l);
}
/* The narrow-group form: the same three operands at any group of 4..124. */
extern "C" int r4d_shape_quant_act_fp8_grp(const RadParam* p, int n_p, int operand,
                                           RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M");
    const int64_t n = pi(p, n_p, "n");
    const int64_t g = pi(p, n_p, "group", 0);
    const uint32_t D = dt_act(p, n_p, "dtype");
    if (g <= 0 || g >= R4D_I8_GROUP) return RAD_E_UNSUPPORTED;
    const RadOpdDesc l[] = {
        opd(D, M, n),
        opd((uint32_t)RAD_F8E4M3, M, n),
        opd((uint32_t)RAD_F32, M, (n + g - 1) / g),
    };
    R4D_PICK(l);
}
/* dequant at E4M3 codes (libref's hook describes int8 codes). */
extern "C" int r4d_shape_dequant_fp8(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M");
    const int64_t n = pi(p, n_p, "n");
    const int64_t g = pi(p, n_p, "group", 0);
    const uint32_t D = dt_act(p, n_p, "dtype");
    if (g <= 0) return RAD_E_UNSUPPORTED;
    const RadOpdDesc l[] = {
        opd((uint32_t)RAD_F8E4M3, M, n),
        opd((uint32_t)RAD_F32, M, (n + g - 1) / g),
        opd(D, M, n),
    };
    R4D_PICK(l);
}
#undef R4D_PICK

/* DeepSeek-V4.1's ops and the GEMMs over llama.cpp's native blocks, using the helpers above. */
#define R4D_PICK RAD_SHAPE_PICK
#include "r4d_ds41_elem_shapes.inc"
#include "r4d_ds41_sparse_shapes.inc"
#include "r4d_ds41_ggml_shapes.inc"
#include "r4d_ds41_walk_shapes.inc"

/* Decompressed MLA prefill ops (Ling-3.0, bailing_hybrid). */
extern "C" int r4d_shape_mla_expand_paged(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), L = pi(p, n_p, "latent_dim"),
                  R = pi(p, n_p, "rope_dim"), bs = pi(p, n_p, "block_size"),
                  off = pi(p, n_p, "offset", 0), ns = pi(p, n_p, "n_seq", 1);
    if (M <= 0 || h <= 0 || L <= 0 || R <= 0 || bs <= 0 || off < 0 || ns <= 0)
        return RAD_E_UNSUPPORTED;
    const int64_t blocks = (off + M + bs - 1) / bs;
    const int64_t pages = ns * ((M + bs - 1) / bs);
    const RadOpdDesc list[] = { opd((uint32_t)RAD_BF16, blocks, 1, bs, L + R),
                                opd_idx(ns, blocks, blocks),
                                opd_idx(ns, 0, 0, off + M),
                                opd((uint32_t)RAD_BF16, h * 256, L),
                                opd((uint32_t)RAD_BF16, pages, h, bs, 512),
                                opd_idx(2, 0, off + M),
                                opd_idx(ns, 0, 0, M) };
    R4D_PICK(list);
}
extern "C" int r4d_shape_mla_gate_slice(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), d = pi(p, n_p, "in_dim");
    if (M <= 0 || h <= 0 || d <= 0) return RAD_E_UNSUPPORTED;
    const RadOpdDesc list[] = { opd((uint32_t)RAD_BF16, M, h, d), opd_none(),
                                opd((uint32_t)RAD_BF16, M, h, 128) };
    R4D_PICK(list);
}
extern "C" int r4d_shape_mla_q_pack(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads");
    if (M <= 0 || h <= 0) return RAD_E_UNSUPPORTED;
    const RadOpdDesc list[] = { opd((uint32_t)RAD_BF16, M, h * 128),
                                opd((uint32_t)RAD_BF16, M, h * 64),
                                opd((uint32_t)RAD_BF16, M, h * 256) };
    R4D_PICK(list);
}
extern "C" int r4d_shape_mla_expand_rows(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), L = pi(p, n_p, "latent_dim"),
                  R = pi(p, n_p, "rope_dim"), bs = pi(p, n_p, "block_size", 16),
                  ns = pi(p, n_p, "n_seq", 1);
    if (M <= 0 || h <= 0 || L <= 0 || R <= 0 || bs <= 0 || ns <= 0) return RAD_E_UNSUPPORTED;
    const int64_t pages = ns * ((M + bs - 1) / bs);
    const RadOpdDesc list[] = { opd((uint32_t)RAD_BF16, M, L + R),
                                opd((uint32_t)RAD_BF16, h * 256, L),
                                opd_idx(ns + 1, 0, M, -1, RAD_OPD_F_IDX_CU),
                                opd((uint32_t)RAD_BF16, pages, h, bs, 512),
                                opd_idx(ns, pages, pages) };
    R4D_PICK(list);
}
extern "C" int r4d_shape_attn_partial(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), d = pi(p, n_p, "head_dim"),
                  bs = pi(p, n_p, "block_size"), ns = pi(p, n_p, "n_seq", 1);
    if (M <= 0 || h <= 0 || d <= 0 || bs <= 0 || ns <= 0) return RAD_E_UNSUPPORTED;
    int64_t ctx = pi(p, n_p, "ctx", 0);
    if (ctx < M) ctx = M;
    const int64_t nblk = (ctx + bs - 1) / bs;
    const RadOpdDesc list[] = { opd((uint32_t)RAD_BF16, M, h, d),
                                opd((uint32_t)RAD_BF16, nblk, h, bs, 2 * d),
                                opd_idx(ns, nblk, nblk),
                                opd_idx(ns, 0, 0, ctx),
                                opd_idx(ns + 1, 0, M, -1, RAD_OPD_F_IDX_CU),
                                opd((uint32_t)RAD_F32, M * h * (d + 2)) };
    R4D_PICK(list);
}
extern "C" int r4d_shape_attn_partial_merge(const RadParam* p, int n_p, int operand,
                                            RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), d = pi(p, n_p, "head_dim");
    if (M <= 0 || h <= 0 || d <= 0) return RAD_E_UNSUPPORTED;
    const RadOpdDesc list[] = { opd((uint32_t)RAD_F32, M * h * (d + 2)),
                                opd((uint32_t)RAD_F32, M * h * (d + 2)) };
    R4D_PICK(list);
}
extern "C" int r4d_shape_attn_combine(const RadParam* p, int n_p, int operand, RadOpdDesc* out) {
    const int64_t M = pi(p, n_p, "M"), h = pi(p, n_p, "heads"), d = pi(p, n_p, "head_dim");
    if (M <= 0 || h <= 0 || d <= 0) return RAD_E_UNSUPPORTED;
    const RadOpdDesc list[] = { opd((uint32_t)RAD_F32, M * h * (d + 2)),
                                opd((uint32_t)RAD_BF16, M, h, d) };
    R4D_PICK(list);
}

/* Fused QSA key-side pass: k [M, n], pos [M], cu [seqs+1], state [seqs, 1, ring, n],
 * sidx [seqs, 1], bt [seqs, blocks], w [n] f32, rope [3, M] (optional), page [work],
 * bpos [work] or [work, 3], nc [seqs], cache [blocks, n]. */
extern "C" int r4d_shape_qsa_work_bkey_tail(const RadParam* p, int n_p, int operand,
                                            RadOpdDesc* out) {
    const int64_t M     = pi(p, n_p, "M");
    const int64_t n     = pi(p, n_p, "n");
    const int64_t ratio = pi(p, n_p, "ratio", 4);
    const int64_t ring  = pi(p, n_p, "ring", ratio);
    const int64_t seqs  = pi(p, n_p, "seqs", 1);
    int64_t       work  = pi(p, n_p, "work", 0);
    if (M <= 0 || n <= 0 || ratio <= 0 || ring < ratio || seqs <= 0) return RAD_E_UNSUPPORTED;
    if (work < seqs) work = (M + ratio - 1) / ratio + seqs;
    const int64_t blocks = std::max<int64_t>(work, M);
    const char* mode = r4d_pgets(p, n_p, "mode");
    const bool mc = mode && (std::strcmp(mode, "mrope") == 0 || std::strcmp(mode, "imrope") == 0);
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc list[] = {
        opd(D, M, n),
        opd_idx(M, 0, blocks * ratio),
        opd_idx(seqs + 1, 0, M + 1, -1, RAD_OPD_F_IDX_CU),
        opd(D, seqs, 1, ring, n),
        opd_idx(seqs, 1, seqs),
        opd_idx(seqs, blocks, blocks),
        opd((uint32_t)RAD_F32, n),
        mc ? opd_idx(3, M, blocks * ratio) : opd_none(),
        opd((uint32_t)RAD_I32, work),
        mc ? opd((uint32_t)RAD_I32, work, 3) : opd((uint32_t)RAD_I32, work),
        opd((uint32_t)RAD_I32, seqs),
        opd(D, blocks, n),
    };
    R4D_PICK(list);
}

/* Fused DFlash2 prepare conv + 128-wide FWHT + i8g quantisation:
 * x [T, H], delta [T, taps*NG], base [taps, H], q [T, H] i8, scale [T, H/group] f32. */
extern "C" int r4d_shape_dflash_conv_had_quant_i8g(const RadParam* p, int n_p, int operand,
                                                   RadOpdDesc* out) {
    const int64_t T    = pi(p, n_p, "T");
    const int64_t H    = pi(p, n_p, "hidden_size");
    const int64_t taps = pi(p, n_p, "taps");
    const int64_t NG   = pi(p, n_p, "NG");
    const int64_t grp  = pi(p, n_p, "group", 128);
    if (T <= 0 || H <= 0 || taps <= 0 || NG <= 0 || grp <= 0 || (H % grp) != 0)
        return RAD_E_UNSUPPORTED;
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc list[] = {
        opd(D, T, H),
        opd(D, T, taps * NG),
        opd(D, taps, H),
        opd((uint32_t)RAD_I8, T, H),
        opd((uint32_t)RAD_F32, T, H / grp),
    };
    R4D_PICK(list);
}

/* Fused DFlash2 finish conv + in-place residual add + RMSNorm:
 * src [T, H], delta [T, taps*NG], base [taps, H], x [T, H], w [H] f32, y [T, H]. */
extern "C" int r4d_shape_dflash_conv_add_rmsnorm(const RadParam* p, int n_p, int operand,
                                                 RadOpdDesc* out) {
    const int64_t T    = pi(p, n_p, "T");
    const int64_t H    = pi(p, n_p, "hidden_size");
    const int64_t taps = pi(p, n_p, "taps");
    const int64_t NG   = pi(p, n_p, "NG");
    if (T <= 0 || H <= 0 || taps <= 0 || NG <= 0) return RAD_E_UNSUPPORTED;
    const uint32_t D = dt_act(p, n_p, "dtype");
    const RadOpdDesc list[] = {
        opd(D, T, H),
        opd(D, T, taps * NG),
        opd(D, taps, H),
        opd(D, T, H),
        opd((uint32_t)RAD_F32, H),
        opd(D, T, H),
    };
    R4D_PICK(list);
}
#undef R4D_PICK
