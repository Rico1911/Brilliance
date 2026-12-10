# r6.2 – gateway queue: operation, tuning, rollback

## Settings
The settings live in `/etc/systemd/system/barmer-model-api.service.d/20-brilliance-queue.conf` on the Homebox.

| Variable | Default | Meaning |
|---|---|---|
| `BRILLIANCE_FIELD_SLOTS` | 6 | Requests on the model at once. It must equal the engine's `max-num-seqs`, so leave it alone. |
| `BRILLIANCE_QUEUE_SIZE` | **24** | Requests that may wait in addition, so 30 are accepted. This is the initial production value. |
| `BRILLIANCE_QUEUE_MAX_WAIT_S` | 600 | Longest wait for a stream. Keepalive comments every 15 s. |
| `BRILLIANCE_QUEUE_MAX_WAIT_NONSTREAM_S` | 60 | Longest wait for a non-streaming request. Cloudflare answers 524 after 100 s without a response. |
| `BRILLIANCE_QUEUE_MAX_MIB` | 96 | Raw request bytes waiting at once (PDF and image bodies). |
| `BRILLIANCE_GATEWAY_STATS_PORT` | 18606 | Loopback-only statistics for the dashboard; 0 turns it off. |
| `MemoryMax` / `TasksMax` | 384M / 200 | Service limits for 30 accepted requests. |

To change a value:
1. Edit the drop-in (or add an override).
2. Run `sudo systemctl daemon-reload && sudo systemctl restart barmer-model-api`.

The engine is not touched. A restart drops the requests running through the gateway at that moment, so restart while the dashboard shows 0 active and 0 waiting.

## Reading the live dashboard
- "Gateway-Warteschlange" shows:
  - active and waiting requests;
  - utilisation, (active + waiting) / 30;
  - the oldest current wait;
  - average and maximum wait over the last 15 minutes;
  - aborted requests (waiting / active);
  - refused requests (queue full / wait limit / engine unavailable).
- The phase table separates:
  - **wait** (queue only);
  - **hand-over** (slot freed → request leaves for the engine);
  - **TTFT after admission** (≈ prefill plus the first token);
  - **decode** (first to last token).
- In the usage table, "Gewartet" and "Ø Wartezeit" are per user and month.

When to resize the queue:
- frequent "Zeitlimit" refusals, or a long average wait, mean more users than the 6 slots can serve in time; a bigger queue only lengthens the wait;
- frequent "voll" refusals with short waits mean the queue is too small.

## Rollback to r6.1
Run `sudo bash ~/brilliance-prod-r62-20261210/homebox/activate-prod.sh rollback`. It:
- restores the r6.1 gateway and dashboard;
- removes the drop-in;
- reloads systemd and restarts both services.

The new usage columns stay; r6.1 ignores them. The desktop needs nothing, because the engine and the bridge are unchanged.
