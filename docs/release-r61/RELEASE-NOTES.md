# Brilliance 0.4.1-r6.1.20261210 – release notes

Changes since 0.4.1-r6.20261210 (frozen, `c8c9c06`). The engine, the kernel bundles, `rad-pdf.exe`, the vision sidecar and the BF16 mmproj are **byte-identical to r6**. r6.1 changes configuration, start scripts and the two production components only: the Homebox gateway and the private bridge.

## Quick win 1: PDF and OCR (production)
- Profile `PROD-R61-S075-DOC.yaml` = `PROD-R6-S075` + `documents: true` + `document-max-mib: 8`.
  - These are the qualified ZX-02 / R6-API settings.
  - Other limits keep the engine defaults: 100 pages a request, 60 s and 2048 MiB per sandboxed reader, and a 512 MiB page cache.
- Text PDFs are read through PDFium.
- Scanned pages go as page images through the BF16 vision sidecar on the RTX 3080 Ti.
- Mixed PDFs use both paths.

## Quick win 2: native document processing (Responses API)
- Bridge (`production/desktop/bridge.py`): it adds the fixed route `POST /v1/responses` beside `/v1/chat/completions`.
  - It requires `input` as a string or a list.
  - Auth, the peer pin, the 16 MiB limit, disconnect detection and cancel are the same as for chat.
- Gateway (`production/homebox/gateway/server.py`) gains `POST /v1/responses`:
  - authentication, admission (6 slots, 503 + Retry-After), heartbeat and abort handling are the same as for chat;
  - usage is booked from the Responses shapes (`input_tokens`, `output_tokens`, `input_tokens_details.cached_tokens`);
  - a stream counts as completed on `response.completed` or `response.incomplete`;
  - `stream_options` is forced only on chat.
- Inline files (`file` / `input_file` with `file_data`) work on both routes: PDFs, UTF-8 text files, and combinations with images.

## Quick win 3: tenant-isolated live-fork agent cache
- The gateway sets `cache_salt` on every model request.
  - The value is `t-` + the first 48 hex characters of HMAC-SHA256(secret, `brilliance-cache-salt-v1:` + user).
  - The secret is `/etc/barmer-model-api/cache-salt.key`: 32 random bytes, root:barmer-ai 0640, created once by `activate-prod.sh`. It never leaves the Homebox.
  - A client-supplied `cache_salt` is always replaced, so no client can choose, guess or join another user's prefix-cache entries (engine CA-07).
- `start-production.ps1` starts the engine with `-AgentCache` (`BRILLIANCE_LIVE_FORK=1`, CA-02/CA-08).
  - A user's concurrent main agent and subagents share one prefill head.
  - Different users never share one.
- The prefix lease (CA-03), prefix-cache persistence (CA-04) and RAM retention are **not** part of r6.1.

## Operations
- `activate-prod.sh update|rollback`, with backup `/opt/brilliance-prod-backup-r61-20261210`. The r5 backup stays untouched.
- Autostart `J:\ai-tools\stack\start-brilliance-r6-onboot.ps1` points at the r6.1 directory. The r6 version is kept as `.r6-20261210.bak`.
- Rollback: see `docs/release-r61/OPERATIONS.md` in the source, or `README.md` here.
