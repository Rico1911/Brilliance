# r6.1 – operation, autostart and rollback

## Topology (unchanged apart from the two routes and the salt)

| Component | Where | r6.1 |
|---|---|---|
| Public API | `https://ai.ewo-trading.de/v1` (Cloudflare tunnel) | `/chat/completions`, `/responses`, `/models`; the four existing API keys |
| Gateway | Homebox `/opt/barmer-model-api/server.py`, `barmer-model-api.service`, 127.0.0.1:18604 | adds the Responses route and the server-side `cache_salt` |
| Salt secret | Homebox `/etc/barmer-model-api/cache-salt.key` | root:barmer-ai 0640, 64 hex characters, created once, never leaves the Homebox |
| Bridge | desktop 100.120.188.9:18138, Homebox peer only | adds the Responses route |
| Engine | desktop 127.0.0.1:18137, `PROD-R61-S075-DOC.yaml` | documents on, `BRILLIANCE_LIVE_FORK=1` |
| Vision | `strata-vision.exe`, BF16 mmproj, RTX 3080 Ti | unchanged |
| Embedding / reranking | llama-server 18086 / 18087 on CUDA0 | unchanged, not touched |

## Tenant salt
- Every authenticated model request (chat and Responses) gets this salt: `cache_salt = "t-" + HMAC-SHA256(secret, "brilliance-cache-salt-v1:" + user)[:48 hex]`.
- If a client sends its own `cache_salt`, it is replaced.
- The salt is stable per user, so one user's main agent and subagents share prefix-cache entries and live-fork heads. Different users never share them.
- If `cache-salt.key` is missing, the gateway derives the secret from the bridge key. It never runs without a salt.

## Start, stop, autostart
- Desktop:
  - start: `_work\releases\brilliance-v041-r61-20261210\scripts\start-production.ps1` (engine with `-AgentCache`, then the bridge);
  - stop: `stop-production.ps1` (bridge first).
- Autostart:
  - the scheduled task `RicoAI-brilliance-r6` runs `J:\ai-tools\stack\start-brilliance-r6-onboot.ps1`;
  - its `$root` now points at the r61 directory;
  - the r6 version is kept beside it as `start-brilliance-r6-onboot.ps1.r6-20261210.bak`.
- Homebox:
  - `sudo bash ~/brilliance-prod-r61-20261210/homebox/activate-prod.sh update`;
  - it checks `SHA256SUMS.txt`, backs up once to `/opt/brilliance-prod-backup-r61-20261210`, creates the salt secret if missing, installs, restarts and rolls back on a failed start.

## Rollback (to r6)
1. Homebox: `sudo bash ~/brilliance-prod-r61-20261210/homebox/activate-prod.sh rollback`. This restores the r6 gateway; the salt file stays and is ignored.
2. Desktop:
   - run r61 `stop-production.ps1`, then r6 `start-production.ps1` (no documents, no live fork);
   - copy the `.r6-20261210.bak` autostart script back.

Order matters:
- **gateway first**, or both at once;
- an r6.1 gateway in front of an r6 engine is safe;
- an r6 gateway in front of the r6.1 engine runs live fork without tenant salts.

The r5 backup `/opt/brilliance-prod-backup-20261208` and its script stay untouched.

## Not in r6.1
- the prefix lease (CA-03);
- prefix-cache persistence (CA-04);
- RAM retention of agent heads.

These are a separate later phase, aimed at better host-RAM use.
