"""离线单项审查、预算及终测分组的回归测试。"""

from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

try:
    import numpy as np
except ModuleNotFoundError:
    np = None
else:
    import audit_weights as aw


@unittest.skipIf(np is None, "训练需要 NumPy")
class AuditTests(unittest.TestCase):
    def test_independent_openings(self):
        groups = aw.partitions(aw.SEEDS, ["IJLOSTZ"])
        starts = [bag for g in groups.values() for bags in g.values() for bag in bags]
        self.assertEqual(len(starts), 3600)
        self.assertEqual(len(set(starts)), len(starts))
        self.assertNotIn("IJLOSTZ", starts)
        self.assertNotIn("OLJSIZT", starts)
        previous = {p for g in aw.split_openings(20261229, 3).values() for p in g}
        self.assertTrue(previous.isdisjoint(starts))
        with self.assertRaises(ValueError):
            aw.partitions([1, 1], [])
        with self.assertRaises(ValueError):
            aw.partitions([1], ["III"])

    def test_one_rollback_from_same_proposal(self):
        old = np.arange(8.)
        new = old + 10
        checked = {}

        def evaluate(label, w):
            checked[label] = w.copy()
            # 开局间波动很大，开局内差值恒定。并列优先 eroded。
            return np.arange(64) + dict(eroded=2, rows=2, holes=1).get(label, 0)

        kept, records = aw.audit(old, new, evaluate)
        self.assertEqual(len(checked), 9)
        for i, feature in enumerate(aw.FEATURES):
            expected = np.arange(8.) + 10
            expected[i] = old[i]
            np.testing.assert_array_equal(checked[feature], expected)
        self.assertEqual([r["feature"] for r in records if r["chosen"]], ["eroded"])
        self.assertEqual(records[1]["se"], 0)
        np.testing.assert_array_equal(kept, checked["eroded"])
        np.testing.assert_array_equal(new, np.arange(8.) + 10)
        np.testing.assert_array_equal(old, np.arange(8.))

    def test_no_runner_up_when_best_gain_equals_se(self):
        # 第一名均值和标准误均为 2，第二名稳定多 1 行，仍应送完整候选。
        def evaluate(label, w):
            return {"landing": [0, 4], "eroded": [1, 1]}.get(label, [0, 0])

        candidate = np.ones(8)
        kept, records = aw.audit(np.zeros(8), candidate, evaluate)
        self.assertFalse(any(r["chosen"] for r in records))
        np.testing.assert_array_equal(kept, candidate)

    def test_independent_confirmation_and_halving(self):
        g = aw.partitions([7], [])[7]
        calls = []

        class Games:
            cost, outcomes = [], []

            def run(self, label, bags, w, mode="score"):
                calls.append((label, bags, w.copy()))
                self.cost.append(dict(locks=len(bags)))
                # 审查集退回井深有利，独立验收持平，需要整批回退。
                return [({"lines": 10 + label.endswith("_audit_wells")}, []) for _ in bags]

        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(io.StringIO()), \
                patch.object(aw, "fit", return_value=(np.ones(8), 3)):
            w, completed = aw.learn(Games(), Path(tmp), g, "audit", aw.BASE, 3, 1832)
            history = aw.read_rows(Path(tmp) / "audit_history.csv")
        self.assertEqual(completed, 2)
        self.assertEqual([float(h["step"]) for h in history], [.1, .05])
        self.assertTrue(all(h["reverted"] == "wells" and h["accepted"] == "False" for h in history))
        for i in range(2):
            chunk = calls[15*i:15*(i+1)]
            self.assertEqual([c[1] for c in chunk], [g[f"train{i}"]] + [g[f"select{i}"]]*3
                             + [g[f"audit{i}"]]*9 + [g[f"confirm{i}"]]*2)
            np.testing.assert_array_equal(chunk[-1][2], chunk[5 + aw.FEATURES.index("wells")][2])
        np.testing.assert_array_equal(w, aw.BASE)

    def test_only_completed_checkpoints(self):
        records = [dict(locks=n, **dict.fromkeys(aw.FEATURES, n)) for n in (5, 10)]
        for cap, value, count in ((4, 0, 0), (5, 5, 1), (9, 5, 1), (10, 10, 2)):
            w, completed = aw.within_budget(records, np.zeros(8), cap)
            self.assertEqual(completed, count)
            np.testing.assert_array_equal(w, np.full(8, value))

    def test_random_ignores_over_budget_winner(self):
        class Games:
            cost = []

            def run(self, label, bags, w):
                self.cost.append(dict(locks=len(bags)))
                return [({"lines": 100 if label.startswith("rs_confirm_") else 0}, []) for _ in bags]

        groups = aw.partitions([7], [])[7]
        best, trials = aw.random_search(Games(), groups, 7, 48 + 31*8 + 47)
        np.testing.assert_array_equal(best, aw.BASE)
        self.assertEqual(len(trials), 31)
        self.assertTrue(all(t["confirm"] == "" for t in trials))

    def test_five_methods_and_summary(self):
        # 用极小单局成本跑通五组。所有开局打平，不接受任何新权重。
        class Games:
            cost, outcomes = [], []

            def run(self, label, bags, w, mode="score"):
                self.cost.append(dict(label=label, locks=len(bags), max_calls=0, seconds=0.))
                return [({"lines": 10}, []) for _ in bags]

        groups = aw.partitions([42], [])[42]
        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(io.StringIO()):
            folder = Path(tmp)
            sub = folder / "42"
            sub.mkdir()
            (sub / "groups.json").write_text(json.dumps(groups), encoding="utf-8")
            game = Games()
            aw.experiment(game, sub, groups, 42, 2500)
            self.assertEqual(sum(c["label"].startswith("test_") for c in game.cost), 5)
            aw.summarize(folder, [42])
            self.assertEqual(len(aw.read_rows(folder / "matches.csv")), 64)
            self.assertEqual(len(aw.read_rows(folder / "weights.csv")), 5)
            self.assertEqual(len(aw.read_rows(folder / "reviews.csv")), 48)
            effort = {r["method"]: r for r in aw.read_rows(folder / "effort.csv")}
            self.assertEqual(int(effort["hybrid"]["attempted"]), 488 + 3 * 916)
            self.assertEqual(int(effort["audit"]["completed"]), 2)
            self.assertLessEqual(int(effort["random"]["charged"]), 2500)
            self.assertGreater(int(effort["random"]["discarded"]), 0)
            self.assertTrue(all(float(r["gain"]) == 0 for r in aw.read_rows(folder / "pairs.csv")))
            groups["test"].reverse()
            (sub / "groups.json").write_text(json.dumps(groups), encoding="utf-8")
            with self.assertRaises(ValueError):
                aw.summarize(folder, [42])
