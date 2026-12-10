# Fork r6 – configuration and operation

## Production profile (`PROD-R6-S075.yaml`)
```yaml
server: { host: 127.0.0.1, port: 18137, log: info }
cards: [0, 1]
models:
  qwen4-iq8r:
    model: <path>/qwen4-35b-a3b-iq8r-df2.rad
    tp: 2
    p2p: off
    tp-wire: exact
    weight-prefetch: off
    max-model-len: 329248
    max-num-seqs: 6
    max-num-batched-tokens: 2048
    kv-resident: 1975488
    gpu-headroom-mib: 1024
    host-headroom-mib: 16384
    kv-cache-dtype: i8
    state-cache-dtype: f32
    ngram-placement: ram
    embedding-placement: ram
    checkpoint-slots: 32
    prefix-cache-mib: 256
    checkpoint-draft-window: true
    deterministic: true
    prefill-interleave: 2
    num-speculative-tokens: 7
    draft-coupling: on
    draft-depth: adaptive
    draft-depth-max: 7
    draft-depth-stop: 0.75
    mm-max-patches: 65536
    temp: 1.0
    top-p: 0.95
    top-k: 20
    min-p: 0.0
    presence-penalty: 0.0
    repetition-penalty: 1.0
    reasoning-effort: xhigh
```
Environment: `BRILLIANCE_AR_NB_RULE=1`; the vision sidecar variables `BRILLIANCE_VISION_SIDECAR`, `BRILLIANCE_VISION_MMPROJ` and `STRATA_VIT_FA=1`.

## Opt-in agent cache
| Variable | Effect |
|---|---|
| `BRILLIANCE_LIVE_FORK=1` | A request whose prompt shares a head of at least `BRILLIANCE_LIVE_FORK_MIN` (2048) tokens with a request still in prefill waits until that head is computed and published, then reuses it. If the leader is cancelled, the followers compute on their own. |
| `BRILLIANCE_PREFIX_LEASE_S` | **Not qualified; leave unset.** Under the profile's exact-resume publishing the lease never triggers. |

**Multi-tenant use:** let every tenant send its own `cache_salt` (any string up to 256 bytes) before enabling these. Without salts, every client of one engine shares the prefix cache. This has been so since 0.4.0, and it allows timing inference about other clients' prompt prefixes.

## Persistence
- `prefix-cache-save: <file>` writes the host tier and the checkpoint slots on a graceful stop or unload, or on `POST /admin/prefix-cache/save` (loopback only without an API key).
- At start the engine loads the file if the model, the build and the KV layout match, then deletes it.
- Nothing is written while serving.

## Monitoring
- `/health`, `/v1/models`, `/metrics` (`radiance:prefill_tokens_total`, `radiance:attn_cached_tokens_total`, `radiance:linear_cached_tokens_total`, `radiance:kv_dropped_tokens_total`, …) and the built-in dashboard at `/`.
- Log line: `live fork: request … waits for request …'s head`.
