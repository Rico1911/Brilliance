# Acceptance summary – fork r6 (0.4.1-r6.20261210)

All measurements use the official sampling contract:
- temperature 1.0, top_p 0.95, top_k 20, min_p 0, seed 42;
- XHigh reasoning with thinking kept, no output limits.

T0 runs are labelled diagnostics. The baseline is the qualified r6 candidate binary (the same profile, built before the release consolidation).

| Check | Result |
|---|---|
| Determinism | T0 hashes 4/4 identical to r5 and to the candidate |
| Quality, 22-task harness | 18/22 (candidate 18/22); best 60 s window 1169.7 vs 1175.6 tok/s |
| Quality, 30-task harness | 24/30 (candidate 24/30); identical reasoning token count; best 60 s window 1486.3 vs 1493.8 tok/s |
| Regression A-B-A-B (single stream) | short 431.5/431.7 vs 433.0/433.5 tok/s; mixed 309.7/310.9 vs 309.7/308.2 tok/s: **no regression** |
| Multi-stream (C2–C6) | same ±8 % spread for both binaries under T1 sampling |
| Long prompt beside 5 decoders | 58k prompt at 5.4–5.7k tok/s, TTFT 10.2–10.7 s; decoders keep 215–219 tok/s |
| Full load | 6 concurrent prompts × 310,421 tokens: 6/6 natural stops, 6/6 correct; VRAM peak 30.23 of 32 GiB; no guard |
| Vision (4096 px) | TTFT 13.2 s; repeat hit 0.26 s |
| Agent workload (8 sessions × 5 turns) | 40/40 turns complete, 639 tok/s |
| Agent cache | live fork 36.8 → 6.2 s; `cache_salt` isolation; persistence restart 6.1 → 1.2 s; lease not qualified |
| API | health/models/metrics/dashboard; streaming TTFT 0.04 s; client cancel frees the slot in 0.22 s |
| PDF / documents | all PDF checks pass (text, scanned, 100 pages, refusals, decompression bomb, 6 parallel) |
| Unit tests (CPU) | config 90, sched 359, server 227, documents 8 (1 skip), abi_layout 13, plugin 54 (2 skip), mem 257: all pass |

## Dashboard rate vs benchmark rate

- **Dashboard:** `decode_tps` is a 1 s moving average that includes prefill steps.
- **Benchmarks:** they report the best 60 s window of the token counter at 4–6 concurrent streams.
- **Comparison:** the two only agree under the same load. Aggregate decode grows with concurrency: 370, 626, 833, 1054, 1211 and 1325 tok/s for 1 to 6 streams.
