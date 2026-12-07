# Windows dual-R9700 Qwen4 IQ8R contribution evidence
AI disclosure: Prepared by ChatGPT (OpenAI GPT-6.2) on behalf of a Brilliance user. The development is materially AI-authored/assisted, including adaptations of existing Radiance and Strata contributions. Credit belongs to their original contributors. No claim that these are original inventions. The operator authorized sharing these non-private aggregate measurements.

## Scope
Hardware: Windows 11 x64, Ryzen 9 5950X, 96 GiB RAM, 2x Radeon AI PRO R9700 (gfx1201), RTX 3080 Ti (sm86) for optional external vision. Text TP2, exact wire, peer off, ROCm 10.2/HIP 7.17. CUDA 13.2 for the separate vision reader. Model: Qwen4-35B-A3B IQ8R DFlash2, 58,201,735,168 bytes, SHA256 0d1e5635e201971665c6e304e85fe039d8a2bbbe8d857a19f70318e9b0428494. Same container as the upstream DF2 two-card profile. Models and proprietary runtime binaries are not distributed here.

GPU results below are from our local v0.4.0 derivative (base 2f85cca, local revision 712ea62; engine SHA256 9a622fe85fc52a93ce69e151f36764c7b3712ea510cdaa60e470a055bcbf4204). They are NOT measurements of pristine main, and not a controlled comparison with the shipping 200k/disk-PLE profile. The proposed code changes have separately been applied to main 8d053a6; the four focused host tests passed there (see below). A full combined build and GPU qualification on that new base remain outstanding.

## Text results
128k x 8 configured, i8 fully resident KV, PLE in pinned RAM, 256 MiB prefix cache and 8 checkpoint slots. S7: DFlash2 coupled adaptive depth, max 7, stop .85. All final 54 run receipts use T1, top_p .95, top_k 20, min_p 0, presence 0, repetition 1, XHigh, thinking/preserve true, seed 42, no artificial output or thinking cap. 144 short/mixed/archive cases, 828 requests audited. One alternate S8 batch case exhausted its 9151-token output reserve; not counted as a natural completion.

| S7 workload | Aggregate decode tok/s (mean of 3) |
|---|---:|
| Short C1/C6/C8 | 424.0 / 703.8 / 803.1 |
| Mixed C1/C6/C8 | 318.3 / 629.7 / 676.1 |
| 8 x ~26k | 545.6 |
| 8 x 121921 actual prompt tokens | 533.8 |

Long archive strict checks: 24/24 at each of the two S7 agent workload lengths. Long-prompt output reserve remains a limitation. Archive is synthetic, not a comprehensive general reasoning evaluation. Reported aggregate prefill proxy is prompt tokens / time to first token, not isolated kernel throughput. CSV contains only aggregate statistics from the original run receipts; empty fields were not present in the corresponding receipt. The attached profile-reference.yaml is a non-shipping example, with local model/install paths removed.
Memory: 17.13 GiB weights and 6.20 GiB KV per AMD card, 24.26 GiB/card held at release startup. PLE table 19.07 GiB pinned in host RAM. No active disk spill, no host KV mirror, no KV streaming misses in resident runs. Keep 2048 MiB GPU and 16384 MiB host headroom. No claim of 8 x 256k fit.

## Optional vision adapter evidence
External persistent Strata reader, asynchronous to the text step loop, exact bounded host-side P5 row cache (128 MiB). Separate reader uses the CUDA FA contributed by leminkozey in https://github.com/Niko1221/Strata/pull/7899 (MIT; Strata copyright Niko1221 and contributors). The engine adapter is inspired by the upstream media-cache design of rkcth, https://codeberg.org/StillDeadcode/radiance/pulls/861, not a wholesale port. No Strata binary or code is bundled in this contribution. SVE1 grid dimensions parsed as nx, ny; BF16 row conversion; worker crash invalidates cached generation.
4096x4096 TTFT (three alternating official T1 repeats, local build): FA off/on 46.26 / 11.79 seconds (3.92x); parallel image 46.90 / 12.89 seconds, concurrent text decode median across runs 205.7 / 215.2 tok/s. P5 cache miss/hit 12.42 / .237 seconds. Kill/restart miss/miss/hit 12.23 / 10.13 / .23 seconds. OCR and chart QA 9/9 exact in each FA mode. FA device oracle min row cosine .999999974, relative RMS .00017. These are isolated reader/cache comparisons, not a claim that external vision is universally faster than native. Local measurements showed the native tower's arena at 65536 patches fall from 1.50 GiB to 510 MiB/rank with offload. Vision cache stores exact-source rows, not equivalent differently encoded pixels. A full ABI review and GPU rerun on main are necessary; do not install old binaries with changed builder context.

## Focused contributions
- Builder span overflow/null geometry: Radiance #917 and rkcth #882, 20 checks on 8d053a6-based branch.
- Adaptive draft statistics beyond 8 rounds and DF2 layer geometry: rkcth #882, 74 host graph checks. The graph checks are not whole-trunk TP3 support or heterogeneous replicated KV restore qualification.
- External vision: 969 exact-cache checks and 103 Windows mock-reader checks, including invalid/truncated SVE1, non-square geometry, worker restart and concurrent cache operations. These are host tests, not GPU benchmarks. No native GPU launches in this review.
All four focused executables were compiled with the current proposed branch headers/sources and the existing compatible Windows brl_compat.lib (win/compat tree object identical). Reproduce with the project's Windows CMake tests, with RAD_BUILD_TESTS=ON. Full build/CI and fresh GPU qualification on main are pending.
Original references: https://codeberg.org/StillDeadcode/radiance/pulls/917 ; https://codeberg.org/StillDeadcode/radiance/pulls/882 ; https://codeberg.org/StillDeadcode/radiance/pulls/861 ; https://github.com/Niko1221/Strata/pull/7899. Radiance PRs #882/#861 author recorded as rkcth in saved upstream API metadata; current Codeberg retrieval was unavailable. Check current status and exact author/license before merge. No model weights, original local paths or private prompts are included.

We are happy to submit these as separate reviewable PRs if useful. Deferred KV/PLE research, negative/no-gain kernels and incomplete sampling/scheduler integrations are intentionally excluded.
