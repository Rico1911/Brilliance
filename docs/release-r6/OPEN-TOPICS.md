# Fork r6 – open topics for the next phase

1. **Agent cache on a multi-tenant endpoint.** The live fork is opt-in. A shared gateway should first send a per-user `cache_salt`. Without it, all clients of one engine share the prefix cache: this has been the case since 0.4.0.
2. **D8-A traversal+load2:** more C1 quality runs, because its +2/82 is not significant.
3. **Fix the shared-head lease:** detect a shared head by a second session reaching a chain tip, not by `n_children`; add a unit test in exact-resume mode, then a GPU A/B.
4. **Prefix-cache persistence in production:** writes only on a graceful stop. This needs an operational decision.
5. **Live-fork counters** in `/metrics` (today they are log lines).
6. **Position-independent caching:** only if client traces show that shared content arrives reordered or edited.
7. **Looped inference:** only with a better adapter.
8. **Tree verification:** only with RDNA4 tree kernels below ~0.2 ms per row.
9. **Upstream 0.4.2/0.4.3 delta:** selective ports.
