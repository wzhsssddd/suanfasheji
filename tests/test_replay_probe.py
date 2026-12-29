"""复盘的配对、候选筛选、计数和中断保护。"""

from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from replay_probe import adaptive, compare, read_game, summarize, verify


class ReplayTests(unittest.TestCase):
    def test_pair_by_piece_and_consistency(self):
        base = {p: (10, 50) for p in "IJLO"}
        steady = verify(base, {p: (12, 55) for p in "OLJI"})
        lucky = verify(base, dict(I=(24, 82), J=(8, 44), L=(8, 44), O=(8, 44)))
        self.assertEqual(steady["delta"], lucky["delta"])
        self.assertEqual(steady["reward"], 0.5)
        self.assertEqual(lucky["reward"], 0.125)
        with self.assertRaises(ValueError):
            verify(base, {p: (12, 55) for p in "IJLS"})

    def test_boundaries(self):
        base = dict(I=(9, 55), T=(10, 56))
        self.assertEqual(verify(base, dict(I=(10, 55), T=(10, 56)))["status"], "reject")
        self.assertEqual(verify(base, dict(I=(10, 55), T=(11, 56)))["status"], "lines")
        self.assertEqual(verify(base, dict(I=(9, 62), T=(10, 63)))["reward"], 0.1)
        self.assertEqual(verify(base, dict(I=(151, 404), T=(150, 403)))["status"], "win")
        self.assertIsNone(verify({"T": (10, 50)}, {"T": (30, 100)})["reward"])

    def test_screening(self):
        # 第 7 个替代落点最佳。前 6 只能找到 +1，4+2 能找到 +3。
        game = dict(id=1, lines=4, locks=50)
        moves = [dict(rank=i, pose=str(i), mix=i in (1, 2, 3, 4, 6, 7),
                      random6=i in (2, 3, 4, 5, 6, 7), features=(i,)*8,
                      end=(lines, 50)) for i, lines in enumerate([4, 5, 4, 3, 3, 4, 4, 7])]
        pairs = {i: {p: moves[i]["end"] for p in "IS"} for i in (0, 1, 7)}
        point = dict(moves=moves, back=4, pairs=pairs, piece="L", bag="IS")
        rows = list(compare(game, point))
        self.assertEqual([r["rank"] for r in rows], [7, 1, 7, 7])
        self.assertEqual([r["tried"] for r in rows], [7, 6, 6, 6])
        self.assertEqual(rows[1]["search_locks"], 24)
        self.assertEqual(rows[1]["check_locks"], 12)
        self.assertEqual(summarize(rows)["hit_rate"], 0.75)
        self.assertEqual(rows[1]["holes"], 1)
        # 仅强制改发后才会多消行的落点不能进入消行学习样本。
        moves[1]["end"] = (4, 51)
        top6 = list(compare(game, point))[1]
        self.assertEqual(top6["delta"], 1)
        self.assertEqual(top6["reward"], 0)
        self.assertEqual(top6["status"], "reject")

    def test_short_bag_and_no_alternative(self):
        game = dict(id=1, lines=5, locks=50)
        move = dict(rank=0, pose="0", mix=0, random6=0, features=(0,)*8, end=(5, 50))
        p = dict(moves=[move], back=1, pairs={}, piece="T", bag="I")
        for r in compare(game, p):
            self.assertEqual(r["status"], "none")
            self.assertIsNone(summarize([r])["hit_rate"])
        p["moves"].append(dict(move, rank=1, mix=1, random6=1, end=(6, 53)))
        p["pairs"] = {0: {"I": (5, 50)}, 1: {"I": (6, 53)}}
        stats = summarize(list(compare(game, p)))
        self.assertEqual(stats["single"], 4)
        self.assertIsNone(stats["pass_rate"])

    def test_partial_file(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "1.txt"
            path.write_text("G 1 IJLOSTZ 8 56\n", encoding="ascii")
            with self.assertRaises(ValueError):
                read_game(path)

    def test_extension_only_if_no_verified_gain(self):
        rows = [dict(id=i, back=b, gain=1, status=status)
                for i, status in enumerate(("lines", "single", "reject"))
                for b in (14, 15)]
        selected = adaptive(rows)
        self.assertEqual([r["id"] for r in selected if r["back"] > 14], [1, 2])
