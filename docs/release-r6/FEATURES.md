# Fork r6 – features, defaults and opt-ins

Release `0.4.1-r6.20261210` of this fork (based on Brilliance 0.4.0 / Radiance 2.6.0, Windows, 2× AMD Radeon AI PRO R9700).

**Legend:**
- **default**: on in the shipped production profile.
- **opt-in**: off unless enabled.
- **new**: added since the previous fork release r5.

## Inference and speculative decoding
| Feature | Status | Setting | New |
|---|---|---|---|
| Qwen4-35B-A3B IQ8R with the DFlash2 drafter, TP2 exact over two R9700 | default | `tp: 2`, `tp-wire: exact` | – |
| DFlash2 coupled adaptive depth ≤ 7 ("S7") | default | `draft-coupling: on`, `draft-depth: adaptive`, `draft-depth-max: 7` | – |
| Depth stop threshold 0.75 (was 0.85) | default | `draft-depth-stop: 0.75` | **yes**: same quality over 82 tasks, +11.7 % solved tasks per hour |
| Traversal verify, load-aware depth | opt-in | `draft-verify: traversal`, `draft-depth-load: on` | – (single-user only) |
| Prefill interleave 2, deterministic placement | default | `prefill-interleave: 2`, `deterministic: true` | – |

## Capacity and memory
| Feature | Status | Setting | New |
|---|---|---|---|
| 6 × 329,248 tokens, KV fully VRAM-resident (1,975,488 tokens) | default | `max-model-len: 329248`, `kv-resident: 1975488` | **yes** (was 6 × 291,840) |
| INT8 KV, FP32 recurrent state, per-layer embeddings and n-gram table in RAM, no disk spill | default | `kv-cache-dtype: i8`, `ngram-placement: ram` | – |

## Prefix cache and agents
| Feature | Status | Setting | New |
|---|---|---|---|
| Prefix cache with a 256 MiB host tier and 32 recurrent-state checkpoints | default | `prefix-cache-mib`, `checkpoint-slots` | – |
| Retiring a session's tip snapshot sweeps dead chains (Radiance #815) | default (fix) | – | yes |
| **Live fork**: simultaneous requests sharing a head of at least 2048 tokens wait for the running prefill of that head instead of computing it again | opt-in | `BRILLIANCE_LIVE_FORK=1` (`BRILLIANCE_LIVE_FORK_MIN`) | **yes** |
| Shared-head lease | **not qualified, off** | `BRILLIANCE_PREFIX_LEASE_S`: code present, but it never triggers under the profile's exact-resume publishing (chains end on the 2048-token grid, so a shared head has no child to detect). Fix planned | yes |
| **`cache_salt`** request field (as in vLLM): requests share cached KV only with the same salt (tenant isolation) | active when a client sends it | chat, completions, responses | **yes** |
| Prefix cache persistence across a graceful restart | opt-in | `prefix-cache-save: FILE`, `POST /admin/prefix-cache/save` | – |

## API and documents
| Feature | Status | Setting | New |
|---|---|---|---|
| OpenAI-compatible chat, completions, responses, models; streaming, tools, cancellation | default | – | – |
| Inline UTF-8 text files in `file` / `input_file` parts | opt-in | `--document-text-max-mib` | yes |
| Native PDF through PDFium in a sandboxed worker (`rad-pdf.exe`) | opt-in | `--documents` | yes |

## ABI
| Feature | Status | New |
|---|---|---|
| Plugin ABI 48 with the fork identity (`brilliance-claude` rev 1) in the layout fingerprint: plugins built against another tree are refused at load | default | **yes** |
| Op schema table strictly sorted (`dflash_couple_propose`), with a test | default | **yes** |

## Not included
- Looped inference (ABI 49), Zero-LoRA loop adapters, early token streaming (D-09), DMTP, tree verification (DDTree), position-independent caching. See [DISCARDED.md](DISCARDED.md).
