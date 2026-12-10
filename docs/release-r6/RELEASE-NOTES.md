# Release notes – fork r6 (0.4.1-r6.20261210)

**Frozen release.** The SpecDec and prefix-cache research of 2026-12-09/10 is consolidated on the r5 line. Hardware: Windows, 2× AMD Radeon AI PRO R9700 (gfx1201), TP2.

## What changed since r5

- **Speculative decoding:** the depth stop threshold drops from 0.85 to **0.75**. Over 82 harness tasks quality stays at 69/82, and solved tasks per hour rise from 82.9 to 92.6.
- **Capacity:** the production profile goes from 6 × 291,840 to **6 × 329,248** tokens, KV fully VRAM-resident (1,975,488 tokens).
- **Agent cache (opt-in):** a *live fork* computes a shared, still uncached prompt prefix once for all concurrent requests (`BRILLIANCE_LIVE_FORK=1`). Six agents on a 48.6k-token head: first token after 6.2 s instead of 36.8 s. Outputs stay bit-identical under T0.
- **`cache_salt` request field:** isolates the prefix-cache entries of one tenant from another. It is inert when the field is absent.
- **Prefix-cache persistence (opt-in):** `POST /admin/prefix-cache/save`, then reload at start-up. A restarted server answers the shared head in 1.2 s instead of 6.1 s.
- **Native document input (opt-in, `--documents`):** text files and PDFs via `rad-pdf.exe` (PDFium). Its licences ship under `share/doc/radiance/third_party/pdfium`.
- **Plugin ABI 48 with a fork identity tag:** plugins built for upstream's layout are refused by name instead of being loaded.

## Not included

- **Not in this branch:** the recurrent loop variants, Zero-LoRA, DMTP, D09, DDTree, HYPIC/PIC.
- **In this branch but inert:** the shared-head *lease* (`BRILLIANCE_PREFIX_LEASE_S`). It never triggers under exact resume and is **not qualified**. See [OPEN-TOPICS.md](OPEN-TOPICS.md).

See [FEATURES.md](FEATURES.md), [DISCARDED.md](DISCARDED.md), [BUILD.md](BUILD.md), [OPERATIONS.md](OPERATIONS.md) and [ACCEPTANCE.md](ACCEPTANCE.md).
