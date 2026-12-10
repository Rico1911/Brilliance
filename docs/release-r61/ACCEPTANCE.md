# r6.1 acceptance (summary)

The full German record is in the project map: `Release-r61-20261210/ABNAHME-R61.md`. The receipts are beside it.

## Local chain
`test_prod_chain.py` runs a mock engine behind the real bridge and gateway: **14/14 OK**.
- Responses, non-stream and stream: usage is booked from both shapes; 400 and 404 where expected.
- An aborted Responses stream frees the engine in under 2 s.
- `cache_salt`: stable per user, different between users, a client value is replaced, and the salt does not contain the user name.

## Public endpoint
- PDF:
  - a text PDF, a scanned PDF (OCR through BF16 vision), and a mixed PDF plus a UTF-8 file through `/v1/responses` (stream and non-stream): all correct;
  - refusals (broken, 150 pages, over the 8 MiB limit, `file_url`): 400, never 500.
- Documents: a UTF-8 text file (chat and Responses) and a text file plus an image: correct.
- Responses stream abort: the engine is free after 0.38 s.
- Tenant isolation:
  - the same user gets 49,152 cached tokens, even when the client sends its own `cache_salt`;
  - **a second user with the identical prompt gets 0**.
- Live fork with 6 agents on a 56k head:
  - cold: 5 followers reuse 56,064 tokens from the leader;
  - warm: TTFT 0.4–0.6 s;
  - leader aborted: all 5 followers finish with 200.

## Regression against r6
- T0 identity: 4/4 identical hashes.
- C1 decode, official T1: short 427.8 / 432.6 tok/s against r6 431.5 / 431.7; mixed 306.8 / 308.8 against 309.7 / 310.9. Both are within noise.
- VRAM: 30.23 GiB a card, the same as r6.
- The public regression block passes: auth, basic, xhigh, vision, cache, abort, tools.
- Parallel: 6/6 natural stops; a 7th request gets 503 with Retry-After.
- Gateway rollback and update cycle: verified.
