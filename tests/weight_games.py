"""训练、复验、留出测试共用的七袋分组和 Exact 模拟。只写指定的实验目录。"""

from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import itertools
from pathlib import Path
import random
import subprocess
import time

from replay_probe import ROOT, read_game

BASE = (-12.63, 6.60, -9.22, -19.77, -13.08, -10.49, -1.61, -24.04)
PIECES = "IJLOSTZ"


def split_openings(seed, batches, exclude=()):
    """按实际首袋排列去重。固定测试和随机搜索用袋，使增加批次也不改变早期分组。"""
    old = set(exclude)
    for filename in ("max_gap_matches.csv", "max_weight_followup.csv"):
        with (ROOT / "tests" / filename).open(encoding="utf-8") as f:
            old.update(r["opening"] for r in csv.DictReader(f))
    available = ["".join(p) for p in itertools.permutations(PIECES) if "".join(p) not in old]
    random.Random(seed).shuffle(available)
    if len(available) < 184 + batches * 148:
        raise ValueError("不重复的首袋不足")
    groups = {"test": available[:64], "random_screen": available[64:72],
              "random_confirm": available[72:120], "pilot": available[-64:]}
    for i in range(batches):
        start = 120 + i*148
        groups[f"train{i}"] = available[start:start+20]
        groups[f"select{i}"] = available[start+20:start+84]
        groups[f"confirm{i}"] = available[start+84:start+148]
    return groups


class Games:
    def __init__(self, folder, tmp, jobs, seed):
        self.jobs, self.seed = jobs, seed
        self.exe = Path(tmp) / "weight_games.exe"
        sources = ["tests/replay_probe.cpp"] + [
            f"core/{m}.cpp" for m in ("planner", "rules", "reach", "eval", "search")]
        # 源码变动后不读取上个版本的模拟结果。
        files = [ROOT / name for name in sources] + sorted((ROOT / "core").glob("*.h"))
        key = hashlib.sha256(b"".join(p.read_bytes() for p in files)).hexdigest()[:16]
        self.cache = Path(folder) / "games" / key
        self.cache.mkdir(parents=True, exist_ok=True)
        subprocess.run(["g++", "-std=c++17", "-O3", "-Wall", "-Wextra", *sources, "-o", self.exe],
                       cwd=ROOT, check=True)
        self.cost = []
        self.outcomes = []

    def run(self, label, openings, weights, mode="score"):
        values = [format(float(x), ".17g") for x in weights]
        key = hashlib.sha256(" ".join(values).encode()).hexdigest()[:16]
        start = time.perf_counter()

        def game(bag):
            # 同一首袋在不同算法下使用相同抽样，且不受线程调度影响。
            seed = (self.seed + int.from_bytes(bag.encode(), "big")) % 2**32 if mode != "score" else 0
            path = self.cache / f"{key}-{bag}-{mode}-{seed}.txt"
            cached = path.exists()
            if not cached:
                tmp = path.with_suffix(".part")
                with tmp.open("wb") as f:
                    subprocess.run([self.exe, "--" + mode, bag, str(seed), *values], stdout=f, check=True)
                tmp.replace(path)
            g, points = read_game(path, window=0 if mode == "score" else 14)
            if g["opening"] != bag:
                raise ValueError("复盘首袋不匹配")
            return g, points, cached

        with ThreadPoolExecutor(self.jobs) as pool:
            records = list(pool.map(game, openings))
        for g, _, cached in records:
            self.outcomes.append(dict(label=label, mode=mode, weight_key=key, cached=cached,
                                      opening=g["opening"], lines=g["lines"], locks=g["locks"],
                                      simulated_locks=g["simulated_locks"], max_calls=g["max_calls"]))
        cost = dict(label=label, mode=mode, games=len(records), cached=sum(v[2] for v in records),
                    locks=sum(g["simulated_locks"] for g, _, _ in records),
                    max_calls=sum(g["max_calls"] for g, _, _ in records),
                    seconds=round(time.perf_counter()-start, 2))
        self.cost.append(cost)
        print(label, mode, len(records), "mean", round(sum(g["lines"] for g, _, _ in records)/len(records), 3),
              "cached", cost["cached"], "seconds", cost["seconds"], flush=True)
        return [(g, points) for g, points, _ in records]
