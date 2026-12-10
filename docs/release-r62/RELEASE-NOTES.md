# Brilliance 0.4.1-r6.2.20261210 – release notes (gateway request queue)

Changes since 0.4.1-r6.1.20261210.

**Unchanged:**
- the engine, kernels, `rad-pdf.exe`, the vision sidecar and the BF16 mmproj;
- the profile `PROD-R61-S075-DOC.yaml` (byte-identical) and therefore the model configuration;
- the bridge;
- tenant isolation (server-side `cache_salt`).

r6.2 changes the Homebox gateway, the usage dashboard and the gateway's systemd drop-in only.

## Gateway request queue
- Admission:
  - 6 requests run on the model (engine `max-num-seqs`);
  - up to **24** more wait in the gateway, so **30** are accepted at once;
  - the queue size is `BRILLIANCE_QUEUE_SIZE` in the drop-in, changed by restarting the gateway, with no engine change.
- Hand-over: a freed slot goes to the next request inside the release itself. The waiting handler is woken, with no polling. The gap from slot release to the request leaving for the engine is measured as "handoff".
- Fair share:
  - the freed slot goes to the waiting user with the fewest running requests; ties go to the oldest request;
  - each user's requests keep their order, so an agent fan-out stays FIFO;
  - one user's requests share that user's prefix cache and live-fork heads; other users never do (`cache_salt`).
- Streams that wait get the 200 header and SSE `: keepalive` comments every 15 s, so Cloudflare never sees an idle origin.
- Non-streaming requests:
  - they have a separate wait limit of 60 s (`BRILLIANCE_QUEUE_MAX_WAIT_NONSTREAM_S`);
  - the reason is Cloudflare's 100 s response timeout (524);
  - streams may wait 600 s (`BRILLIANCE_QUEUE_MAX_WAIT_S`).
- Aborts: a client that hangs up while waiting leaves the queue at once. It never reaches the engine and is booked once, as aborted.
- Memory:
  - the waiting budget is `BRILLIANCE_QUEUE_MAX_MIB` = 96 MiB of raw request bodies, checked from Content-Length **before** the body is read;
  - waiting requests hold only their raw bytes;
  - the service has `MemoryMax=384M` and `TasksMax=200` (drop-in; r6.1 had the unit defaults of 128M and 90).
- 503 with Retry-After is sent only when:
  - the queue is full (count or bytes);
  - the wait limit passes (a stream already past its header gets an SSE error event with `code: queue_timeout`);
  - the model is unavailable.
- Usage booking:
  - still exactly one booking per request;
  - new additive columns `queued`, `wait_seconds` and `queue_timeouts`;
  - wait-limit refusals also count as `blocked`.
- Statistics:
  - loopback-only `127.0.0.1:18606/stats`, which is not behind the tunnel;
  - it reports active, waiting, utilisation, oldest wait, counters, and a 15-min window of wait, hand-over, TTFT after admission (≈ prefill) and decode.

## Dashboard (Homebox, 100.68.79.59:18605)
- Live view, new "Gateway-Warteschlange" block:
  - active and waiting requests, queue utilisation, oldest wait, average and maximum wait;
  - aborted requests (waiting / active) and refused requests (full / wait limit / engine);
  - a phase table with wait, hand-over, TTFT after admission and decode.
- Usage table: new columns "Gewartet" and "Ø Wartezeit". The request summary shows refusals and wait-limit refusals.
