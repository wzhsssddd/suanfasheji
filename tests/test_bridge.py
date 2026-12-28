"""AI 辅助编写。通过真实的本机 HTTP、Python 和 C++ 进程验证发牌。"""
import json
import threading
import unittest
from http.server import ThreadingHTTPServer
from urllib.request import Request, urlopen

import policy
import run


def snapshot():
    rows = [".........."] * 35 + [
        "#........#", "#........#", "#.......##", "#.#...#.##", "###..#####"
    ]
    return {
        "remainingBag": list("IJLOSTZ"),
        "board": [[0 if c == "." else "T" for c in row] for row in rows],
        "lines": 12, "hold": None, "next": [], "active": None,
    }


class Bridge(unittest.TestCase):
    def setUp(self):
        saved = policy.DEALER_MODE, policy.USE_SEVEN_BAG
        self.addCleanup(self.restore, saved)
        policy.USE_SEVEN_BAG = True

    @staticmethod
    def restore(saved):
        policy.DEALER_MODE, policy.USE_SEVEN_BAG = saved

    def test_protocol(self):
        s = snapshot()
        cells = policy._encode_board(s["board"])
        with policy._lock:
            for command in ["DEAL II " + cells, "DEAL I .", "DEAL X " + cells,
                            "DEAL J " + cells + " 1 - - nope"]:
                self.assertTrue(policy._ask_dealer(command).startswith("ERR "))
            self.assertEqual(policy._ask_dealer("DEAL O " + cells), "OK O")
        policy.DEALER_MODE = "exact"
        self.assertEqual(policy.choose_piece(s), "T")
        self.assertEqual(policy.choose_piece(dict(s, dealerMode="gap")), "T")
        policy.USE_SEVEN_BAG = False
        self.assertEqual(policy.choose_piece(s), "Z")

    def test_multi_round_and_random(self):
        state = dict(snapshot(), board=[[0]*10 for _ in range(40)], lines=0,
                     bagK=1, bagCounts=[1]*7)
        self.assertEqual(policy.choose_piece(dict(state, dealerMode="minimax3")), "O")
        io = dict(state, remainingBag=["I", "O"], bagCounts=[1, 0, 0, 1, 0, 0, 0])
        self.assertEqual(policy.choose_piece(dict(io, dealerMode="minimax")), "O")
        self.assertEqual(policy.choose_piece(dict(io, dealerMode="minimax2")), "I")
        self.assertEqual(policy.choose_piece(dict(state, dealerMode="minimax3", bagK=0)), "S")

        for k in (1, 2, 10):
            counts = [k]*7
            for _ in range(7*k):
                legal = [c for c, n in zip(policy.TYPES, counts) if n]
                piece = policy.choose_piece(dict(state, dealerMode="random", bagK=k,
                                                 remainingBag=legal, bagCounts=counts))
                self.assertIn(piece, legal)
                counts[policy.TYPES.index(piece)] -= 1
            self.assertEqual(counts, [0]*7)

        for changes in ({"bagK": 11}, {"bagK": True}, {"bagK": 0, "bagCounts": [0]*7},
                        {"bagK": 2, "dealerMode": "exact"}, {"bagCounts": [1]*6},
                        {"bagCounts": [2]*7}, {"remainingBag": ["I"]}):
            bad = dict(state, dealerMode="random")
            bad.update(changes)
            with self.assertRaises(ValueError):
                policy.choose_piece(bad)
        cells = policy._encode_board(state["board"])
        with policy._lock:
            for bag, options in (("II", "random 1"), ("I", "minimax2 0"), ("IO", "gap 2"),
                                 ("I", "random 11"), ("O", "random 2 extra")):
                self.assertTrue(policy._ask_dealer(f"DEAL {bag} {cells} 0 - - {options}").startswith("ERR "))

    def test_http_and_preview(self):
        policy.DEALER_MODE = "hybrid"
        with ThreadingHTTPServer(("127.0.0.1", 0), run.GameHandler) as server:
            server.origin = f"http://127.0.0.1:{server.server_port}"
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                s = snapshot()
                order = ""
                for _ in range(7):
                    req = Request(server.origin + "/api/piece", json.dumps(s).encode(),
                                  {"Origin": server.origin, "Content-Type": "application/json"})
                    with urlopen(req, timeout=15) as response:
                        p = json.load(response)["piece"]
                    self.assertIn(p, s["remainingBag"])
                    s["remainingBag"].remove(p)
                    order += p
                    if not s["active"]:
                        s["active"] = {"type": p}
                    elif len(s["next"]) < 4:
                        s["next"].append(p)
                    else:
                        s["hold"] = s["active"]["type"]
                        s["active"] = {"type": s["next"].pop(0)}
                        s["next"].append(p)
                self.assertEqual(sorted(order), list("IJLOSTZ"))
            finally:
                server.shutdown()
                thread.join()
