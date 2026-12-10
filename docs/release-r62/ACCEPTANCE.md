# r6.2 acceptance (summary)

The full record is in the project map: `Release-r62-20261210/ABNAHME-R62.md`.

## Local chain tests
Mock engine, loopback: 23 of 23 OK. They cover:
- 30 accepted, the 31st gets 503;
- fair share;
- fan-out order;
- keepalive while waiting;
- abort while waiting;
- wait limits;
- byte budget;
- no idle gap;
- `/stats`;
- single booking;
- per-user `cache_salt`.

## Real engine, staging gateway
Two users, T1, XHigh. Wait is measured separately from prefill/TTFT and decode.

| Concurrent | Result | Queued | Wait (avg / max) | Aggregate |
|---|---|---|---|---|
| 6 | 6 of 6 complete | 0 | – | 577 tok/s |
| 12 | 12 of 12 complete | 6 | 3.3 / 4.7 s | 631 tok/s |
| 24 | 24 of 24 complete | 18 | 7.8 / 16.2 s | 713 tok/s |
| 30 | 30 of 30 complete | 24 | 10.1 / 23.9 s | 728 tok/s |
| 30 + 31st | 31st gets 503 + Retry-After; the 30 complete | 24 | – | – |

- Hand-over from a freed slot: 0.0 ms.
- Abort while waiting: the request is removed within 0.21 s and never reaches the engine.
- Fan-out: 8 agents and a second user, 12 of 12 OK, and the second user is not starved.

## Production, public URL
- Fan-out: 12 of 12 OK, all 8 agents served from the cache (28,480 tokens).
- Abort while waiting: removed in 0.1 s.
- Keepalive passes Cloudflare.

The engine and profile are unchanged, so no engine benchmark was rerun.
