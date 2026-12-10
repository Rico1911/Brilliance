# Fork r6 – discarded and deferred approaches

None of these is in the r6 release branch. Where code exists, it stays on its own research branch in the local repository; those branches are not published.

| Approach | Status | Reason (measured unless stated) |
|---|---|---|
| DMTP (MTP round 1 + diffusion drafter, coupled, adaptive) | no gain | Exact and working, but 3–24 % slower than S7 on the same binary. Coupling raised T1 acceptance (mixed 0.705 → 0.816). Replication and q_temp gave nothing. Even idealised drafter costs do not beat S7 in the high-acceptance regime. |
| DDTree (tree verification) | no go | No gfx1201 tree kernels. Measured 0.72 ms per extra verify row at C1 (depth 1/3/7: 8.57/9.98/12.88 ms per step), so break-even is out of reach. |
| DForkTree | blocked | Its PMI table exists only for Qwen3.5; a Qwen4 table needs ~100k answers. Requires tree verification. |
| PaPaSpec, LinearSpec | blocked / not applicable | No trained Qwen4 drafter. Architecture not compatible with the DFlash2 head. |
| LibraSpec | already present | Marginal-gain depth equals the existing adaptive stop. |
| Hybrid lookup drafting (`draft-hybrid`) | no gain | mixed C1 −2 %, C6 −5 % (noise ±7 %), agent workload +1.4 %. |
| Early token streaming under adaptive depth (D-09) | no gain | No throughput benefit. |
| Looped inference (Radiance #970, T=2, ABI 49) | not adopted | With the available Qwen4 loop adapter at T=2 the 22-task oracle fell from 17/22 to 0/22 (runs to the context limit), and to 15/22 vs 20/22 after a fix. |
| Zero-LoRA loop adapters | deferred | No quality gain shown. |
| Depth parameters: stop 0.80/0.90, min 2/3, stat path, lag 0, load rule from 3/4 | discarded | Behind the baseline or within noise in the screening. |
| D8-A drafter (alternative DFlash2 head) | not adopted | 63/82 tasks vs 69/82. With traversal+load2: 71/82, +2, not significant, −12 % solved per hour. |
| Position-independent caching (HYPIC-style) | archived | The exact prefix path already saves 97 % (sequential subagents) and 83 % (simultaneous, live fork) of the prefill in the measured agent cases. On INT8 KV with baked-in RoPE, PIC would be approximate and need new re-rotation kernels and quality gates. |
| NVMe checkpoint tier (`checkpoint-dir`) | not enabled | It is an active disk path. No measured need. |
