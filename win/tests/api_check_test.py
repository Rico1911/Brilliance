#!/usr/bin/env python3
"""Brilliance: api_check.py's embeddings_compare keeps the prompt names with its vectors (0.3.2).

On 2026-11-28 a proof compared EmbeddingGemma 2's vectors with a dump from 2026-11-17 that had been
made with --query-prompt query --doc-prompt document, ran without them, and reported a drift that
was the prompts, not the engine. api_check now writes the prompt names into each --dump and holds
them against --compare's before it sends a request. Checked here, against a fake embeddings server
whose vectors depend on the prompt name, as the real model's do:
  - a dump records the prompt names, and a run with the same names compares and passes;
  - a run with other names (none against query/document, or the reverse) is refused before any
    embeddings request, with a message naming both settings and the flags to rerun with;
  - an older dump with no recorded options still compares, with a warning that they are unknown;
  - the fake's vectors really do move with the prompt (so the refusal guards a real difference).
Standard library only; the fake listens on a loopback port the system picks. No radiance, no card.
Scratch goes under RAD_TEST_TMPDIR (ctest sets it in the build tree).
"""
import hashlib
import http.server
import json
import math
import os
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

API_CHECK = Path(__file__).resolve().parents[1] / "tools" / "api_check.py"


def vector(text, prompt):
    """A unit vector of 16 that depends on the prompt name as well as the text."""
    h = hashlib.sha256(("%s|%s" % (prompt or "", text)).encode("utf-8")).digest()
    v = [b - 127.5 for b in h[:16]]
    n = math.sqrt(sum(x * x for x in v))
    return [x / n for x in v]


class Fake(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self):
        self.embed_requests = 0
        super().__init__(("127.0.0.1", 0), Handler)

    @property
    def url(self):
        return "http://127.0.0.1:%d" % self.server_address[1]


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, status, obj):
        b = json.dumps(obj).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        if self.path == "/v1/models":
            return self._send(200, {"data": [{"id": "fake-embed",
                                              "capabilities": {"embedding": True}}]})
        self._send(404, {"error": {"message": "no such route"}})

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = json.loads(self.rfile.read(n) or b"{}")
        if self.path != "/v1/embeddings":
            return self._send(404, {"error": {"message": "no such route"}})
        self.server.embed_requests += 1
        inputs = body["input"] if isinstance(body["input"], list) else [body["input"]]
        rows = [{"object": "embedding", "index": i,
                 "embedding": vector(json.dumps(x), body.get("prompt_name"))}
                for i, x in enumerate(inputs)]
        self._send(200, {"object": "list", "data": rows, "model": "fake-embed",
                         "usage": {"prompt_tokens": 3 * len(inputs), "total_tokens": 3 * len(inputs)}})


class EmbeddingsCompareOptions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fake = Fake()
        threading.Thread(target=cls.fake.serve_forever, daemon=True).start()
        base = os.environ.get("RAD_TEST_TMPDIR")
        if base:
            os.makedirs(base, exist_ok=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix="api_check_test-", dir=base or None)
        cls.dir = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.fake.shutdown()
        cls.fake.server_close()
        cls.tmp.cleanup()

    def api_check(self, *args):
        before = self.fake.embed_requests
        p = subprocess.run([sys.executable, "-I", "-B", str(API_CHECK), "--url", self.fake.url,
                            "--only", "embeddings_compare"] + list(args),
                           capture_output=True, text=True, timeout=60)
        return p.returncode, p.stdout + p.stderr, self.fake.embed_requests - before

    def dump(self, name, *prompts):
        path = self.dir / name
        code, out, _ = self.api_check("--dump", str(path), *prompts)
        self.assertEqual(code, 0, out)
        return path

    def test_dump_records_the_prompt_names(self):
        path = self.dump("prompted.json", "--query-prompt", "query", "--doc-prompt", "document")
        d = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(d["_options"], {"query_prompt": "query", "doc_prompt": "document"})
        self.assertEqual(len(d["query0"]), 16)
        path = self.dump("plain.json")
        d = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(d["_options"], {"query_prompt": None, "doc_prompt": None})

    def test_matching_options_compare(self):
        ref = self.dump("ref-match.json", "--query-prompt", "query", "--doc-prompt", "document")
        code, out, sent = self.api_check("--compare", str(ref),
                                         "--query-prompt", "query", "--doc-prompt", "document")
        self.assertEqual(code, 0, out)
        self.assertIn("PASS  embeddings_compare", out)
        self.assertIn("min cosine 1.000000", out)
        self.assertIn("the dump's options match (--query-prompt query --doc-prompt document)", out)
        self.assertNotIn("WARNING", out)
        self.assertGreater(sent, 0)
        ref = self.dump("ref-plain.json")
        code, out, _ = self.api_check("--compare", str(ref))
        self.assertEqual(code, 0, out)
        self.assertIn("the dump's options match (no --query-prompt and no --doc-prompt)", out)

    def test_mismatched_options_are_refused(self):
        ref = self.dump("ref-prompted.json", "--query-prompt", "query", "--doc-prompt", "document")
        # The 2026-11-28 case: a reference with the task prompts, a run without them.
        code, out, sent = self.api_check("--compare", str(ref))
        self.assertEqual(code, 1, out)
        self.assertIn("FAIL  embeddings_compare", out)
        self.assertIn("was dumped with --query-prompt query --doc-prompt document; this run has "
                      "no --query-prompt and no --doc-prompt", out)
        self.assertIn("rerun with --query-prompt query --doc-prompt document to compare against it",
                      out)
        self.assertEqual(sent, 0, "a refused comparison sends no embeddings request")
        # The reverse, and one name of two different.
        plain = self.dump("ref-unprompted.json")
        code, out, sent = self.api_check("--compare", str(plain), "--query-prompt", "query",
                                         "--doc-prompt", "document")
        self.assertEqual(code, 1, out)
        self.assertIn("was dumped with no --query-prompt and no --doc-prompt; this run has "
                      "--query-prompt query --doc-prompt document", out)
        self.assertEqual(sent, 0)
        code, out, _ = self.api_check("--compare", str(ref), "--query-prompt", "query")
        self.assertEqual(code, 1, out)
        self.assertIn("this run has --query-prompt query.", out)
        # A refused comparison writes no --dump either.
        fresh = self.dir / "not-written.json"
        code, out, _ = self.api_check("--compare", str(ref), "--dump", str(fresh))
        self.assertEqual(code, 1, out)
        self.assertFalse(fresh.exists())

    def test_old_dump_warns(self):
        ref = self.dump("ref-new.json", "--query-prompt", "query", "--doc-prompt", "document")
        d = json.loads(ref.read_text(encoding="utf-8"))
        del d["_options"]
        old = self.dir / "ref-old.json"
        old.write_text(json.dumps(d), encoding="utf-8")
        code, out, _ = self.api_check("--compare", str(old), "--query-prompt", "query",
                                      "--doc-prompt", "document")
        self.assertEqual(code, 0, out)
        self.assertIn("WARNING: %s records no request options" % old, out)
        self.assertIn("options unknown (an older dump)", out)
        # Without the prompts the old dump is still compared, warned, and the drift shows.
        code, out, _ = self.api_check("--compare", str(old))
        self.assertEqual(code, 1, out)
        self.assertIn("WARNING", out)
        self.assertIn("differs from", out)

    def test_the_fake_moves_with_the_prompt(self):
        self.assertNotEqual(vector("x", None), vector("x", "query"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
