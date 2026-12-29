"""玩家训练的分组、拟合、复验和独立确认。"""

import csv
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from replay_probe import read_game
from weight_games import BASE, split_openings

try:
    import numpy as np
except ModuleNotFoundError:
    np = None
else:
    import learn_weights as lw


class OpeningTests(unittest.TestCase):
    def test_disjoint_groups(self):
        groups = split_openings(405, 3, ["IJLOSTZ"])
        starts = [bag for values in groups.values() for bag in values]
        self.assertEqual(len(set(starts)), 184 + 3*148)
        self.assertNotIn("IJLOSTZ", starts)
        self.assertNotIn("OLJSIZT", starts)  # 旧实验的首个首袋
        self.assertEqual(groups["test"], split_openings(405, 2, ["IJLOSTZ"])["test"])


@unittest.skipIf(np is None, "训练需要 NumPy")
class LearningTests(unittest.TestCase):
    def test_within_position(self):
        def case(offset, repeats):
            return dict(moves=[
                dict(dead=False, features=[offset+i, offset-i]+[offset]*6, end=(80-offset+i, 3))
                for i in range(3) for _ in range(repeats)
            ] + [dict(dead=True, features=[999]*8, end=(0, 0))])

        d, n = lw.fit([case(0, 1), case(50, 3)])
        self.assertEqual(n, 2)
        self.assertGreater(d[0], 0)
        self.assertLess(d[1], 0)
        np.testing.assert_allclose(d[2:], 0)
        np.testing.assert_allclose(lw.fit([case(0, 1)])[0], d)
        np.testing.assert_allclose(lw.fit([dict(moves=[])])[0], 0)

    def test_all_outcomes_and_length(self):
        # 原落点是本组最优，差值法无样本，较差落点仍能给回归提供信息。
        point = dict(moves=[dict(dead=False, features=[i]+[0]*7, end=(10-i, 50))
                            for i in range(3)])
        self.assertEqual(lw.difference([point])[1], 0)
        d, _ = lw.fit([point])
        self.assertLess(d[0], 0)
        w = lw.proposal(BASE, d, 0.3)
        self.assertAlmostEqual(np.linalg.norm(w), np.linalg.norm(BASE))
        np.testing.assert_array_equal(lw.proposal(BASE, np.zeros(8), 0.1), BASE)

    def test_natural_replies_are_not_evidence(self):
        raw = """G 0 IJLOSTZ 1 8
S 1 0 O IJST .
A 0 0 1 1 0 0 0 1 8 0 0 0 0 0 0 0 0
A 1 0 2 2 1 0 0 3 9 0 0 0 0 1 0 0 0
N 1 I J
P 0 S 2 9
P 1 S 3 9
P 0 T 2 9
P 1 T 3 9
C 1 1 1
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "sample.txt"
            path.write_text(raw, encoding="ascii")
            _, pts = read_game(path, 14)
            self.assertEqual(lw.difference(pts)[1], 1)
            path.write_text(raw.replace("P 0 S", "P 0 I"), encoding="ascii")
            with self.assertRaises(ValueError):
                read_game(path, 14)

    def test_selection_and_rejection(self):
        groups = split_openings(17, 1)
        calls = []

        def scores(_, label, openings, w):
            calls.append(openings)
            return [[5]*64, [8]*64, [9]*64, [7]*64, [6]*64, [5]*64][len(calls)-1]

        with patch.object(lw, "scores", scores):
            new, trials, result = lw.evaluate_batch(None, groups, 0, "ridge", BASE,
                                                    np.ones(8), lw.STEPS)
        self.assertEqual(calls, [groups["select0"]]*4 + [groups["confirm0"]]*2)
        self.assertEqual(result["step"], 0.2)
        self.assertFalse(result["accepted"])
        self.assertEqual(len(trials), 3)
        np.testing.assert_array_equal(new, BASE)

    def test_paired_error(self):
        change, se = lw.paired([4, 6, 8], [3, 5, 7])
        self.assertEqual((change, se), (1.0, 0.0))

    def test_no_test_openings_during_training(self):
        groups = split_openings(5, 2)
        seen = set()

        class NoMoves:
            cost = []

            def run(self, label, openings, weights, mode="score"):
                seen.update(openings)
                return [({"lines": 5}, []) for _ in openings]

        with tempfile.TemporaryDirectory() as tmp:
            dst = Path(tmp)
            weights = lw.train(NoMoves(), dst, groups, 2, 0.05, ("ridge",))
            np.testing.assert_array_equal(weights["ridge"], BASE)
            with (dst / "candidates.csv").open(encoding="utf-8") as f:
                steps = [float(r["step"]) for r in csv.DictReader(f)]
            np.testing.assert_allclose(steps, [.1, .2, .3, .05, .1, .15])
        self.assertTrue(seen.isdisjoint(groups["test"]))
        self.assertEqual(len(seen), 296)
