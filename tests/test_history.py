"""AI 辅助编写。使用临时 SQLite 文件，不影响本机游戏战绩。"""
import json
from pathlib import Path
import tempfile
import threading
import unittest
from urllib.request import Request, urlopen
from urllib.error import HTTPError
from uuid import uuid4

from history import History
import policy
import run


def match(i):
    return dict(id=str(uuid4()), strategy=("exact" if i % 2 else "rollout"),
                score=100 * i, lines=i, pieces=10 * i, result="over")


class HistoryTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "results.sqlite3"
        self.history = History(self.path)
        saved = policy.USE_SEVEN_BAG
        self.addCleanup(setattr, policy, "USE_SEVEN_BAG", saved)
        policy.USE_SEVEN_BAG = True

    def test_recent_and_totals_after_restart(self):
        self.assertEqual(self.history.snapshot()["recent"], [])
        for i in range(1, 24):
            self.history.record(match(i))
        won = dict(match(24), result="won", lines=152)
        self.history.record(won)
        self.history.record(won)
        data = History(self.path).snapshot()
        self.assertEqual([m["score"] for m in data["recent"]], list(range(2400, 400, -100)))
        self.assertEqual(data["totals"]["rollout"], {
            "strategy": "rollout", "games": 12, "wins": 1, "score": 15600,
            "lines": 284, "pieces": 1560, "best": 2400,
        })
        self.assertEqual(data["summary"]["rollout"]["games"], 10)
        self.assertEqual(data["summary"]["rollout"]["score"], 15000)
        self.assertEqual(data["summary"]["exact"]["best"], 2300)
        self.assertEqual(data["totals"]["exact"]["games"], 12)

    def test_separate_bag_rules(self):
        for k in (0, 1, 2):
            self.history.record(dict(match(k), strategy="minimax3", bagK=k))
        totals = self.history.snapshot()["totals"]
        self.assertEqual(set(totals), {"minimax3", "minimax3@0", "minimax3@2"})
        self.assertTrue(all(item["games"] == 1 for item in totals.values()))
        with self.assertRaises(ValueError):
            self.history.record(dict(match(1), strategy="exact", bagK=2))

    def test_bad_match(self):
        for field, value in [("score", -1), ("pieces", True), ("lines", 150),
                             ("strategy", "wrong"), ("result", "won"), ("result", "paused"),
                             ("result", "error"), ("id", "invalid")]:
            with self.assertRaises(ValueError):
                self.history.record(dict(match(2), **{field: value}))
        self.assertEqual(self.history.snapshot()["totals"], {})

    def test_api_and_real_mode(self):
        self.assertEqual(policy.effective_mode("hybrid"), "hybrid")
        with self.assertRaises(ValueError):
            policy.effective_mode("other")
        policy.USE_SEVEN_BAG = False
        self.assertEqual(policy.effective_mode("exact"), "minimax")
        policy.USE_SEVEN_BAG = True
        server = run.ThreadingHTTPServer(("127.0.0.1", 0), run.GameHandler)
        self.addCleanup(server.server_close)
        server.origin = f"http://127.0.0.1:{server.server_port}"
        server.history = self.history
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join)
        self.addCleanup(server.shutdown)

        url = server.origin + "/api/history"
        def post(record, origin=server.origin):
            req = Request(url, json.dumps(record).encode(),
                          {"Origin": origin, "Content-Type": "application/json"})
            with urlopen(req, timeout=5) as response:
                return json.load(response)

        record = match(1)
        for bad, origin, code in [(record, "https://example.org", 403), ({}, server.origin, 400)]:
            with self.assertRaises(HTTPError) as e:
                post(bad, origin)
            self.assertEqual(e.exception.code, code)
            e.exception.close()
        self.assertEqual(post(record), post(record))
        with urlopen(url, timeout=5) as response:
            self.assertEqual(json.load(response)["totals"]["exact"]["games"], 1)
