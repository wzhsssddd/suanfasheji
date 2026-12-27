"""AI 辅助编写。整局配对对照、网页回放和接手后首袋损失复核，不写入游戏战绩。"""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
from statistics import mean, median
import subprocess
import tempfile

from benchmark_matches import ROOT, replay

BASE = ("minimax", "rollout", "exact", "hybrid")
GROUPS = ("original", "max", "board", "gap")
MODES = [name + tag for tag in ("", "_max", "_board") for name in BASE] + ["gap"]
FOLLOWUP = ["rollout", "rollout_max", "exact", "exact_max"]


def compile_trace(folder):
    exe = folder / ("trace.exe" if os.name == "nt" else "trace")
    core = [f"core/{name}.cpp" for name in ("planner", "rules", "reach", "eval", "search")]
    subprocess.run(["g++", "-std=c++17", "-O3", "tests/match_trace.cpp", *core, "-o", exe],
                   cwd=ROOT, check=True)
    return exe


def collect(folder, exe, i):
    paths = [folder / f"{group}{i}.txt" for group in GROUPS]
    games = {}
    for path in paths:
        for line in path.read_text(encoding="ascii").splitlines():
            data = line.split()
            assert int(data[0]) == i and len(data) == 13
            games.setdefault(data[1], []).append(data)
    assert list(games) == MODES
    # 单步 Min-Max 本来就用了完整 MAX。逐块对比方块、操作、累计消行、状态和棋盘。
    def steps(name):
        return [r[3:5] + r[7:10] for r in games[name]]
    assert steps("minimax") == steps("minimax_max")
    start = 7 if i else 0
    assert all(steps(mode)[:start] == steps("minimax")[:start] for mode in MODES)
    board = games["minimax"][6][9] if i else "." * 400
    lines = int(games["minimax"][6][7]) if i else 0
    details = {}
    queries = []
    for mode, rows in games.items():
        first = rows[start:start+7]
        order = "".join(r[3] for r in first)
        assert "".join(sorted(order)) == "IJLOSTZ"
        queries.append(f"{board} {lines} {order}\n")
        info = dict(first_order=order, first_lines=int(first[-1][7])-lines)
        if mode == "gap":
            plans = [(int(r[10]), int(r[11])) for r in rows if int(r[10]) >= 0]
            assert len(plans) == (len(rows)-start+6)//7
            assert all(0 <= lo <= hi for lo, hi in plans)
            info.update(first_upper=plans[0][1], plans=len(plans), certified=sum(a == b for a,b in plans),
                        lower_sum=sum(a for a,b in plans), upper_sum=sum(b for a,b in plans))
        details[mode] = info
    # 在 Exact 和 Gap 第一次选出不同序列的那一袋，双方仍从完全相同的盘面出发。
    # 如果某一方未能发完这一袋，不伪造剩下的发牌顺序。
    divergent = []
    a, b = games["exact"], games["gap"]
    t = next((t for t,(x,y) in enumerate(zip(a,b)) if x[3] != y[3]), None)
    if t is not None and (t//7+1)*7 <= min(len(a),len(b)):
        k = t//7*7
        assert k == 0 or a[k-1][7:10] == b[k-1][7:10]
        cells = a[k-1][9] if k else "." * 400
        previous = int(a[k-1][7]) if k else 0
        divergent = ["exact", "gap"]
        for mode in divergent:
            bag = games[mode][k:k+7]
            order = "".join(r[3] for r in bag)
            details[mode].update(div_bag=(k-start)//7+1, div_order=order,
                                 div_lines=int(bag[-1][7])-previous)
            queries.append(f"{cells} {previous} {order}\n")
    check = subprocess.run([exe, "audit"], input="".join(queries), text=True,
                           stdout=subprocess.PIPE, check=True).stdout.splitlines()
    assert len(check) == len(queries)
    for mode, pair in zip(divergent, check[len(MODES):]):
        details[mode]["div_gap"] = max(map(int, pair.split()))
    for mode, pair in zip(MODES, check):
        a, b = map(int, pair.split())
        details[mode].update(gap12=a, gap64=b, gap_lower=max(a,b))
        if mode == "gap":
            assert a == int(games[mode][start][10])
    return paths, details


def verify(folder, exe, games, jobs):
    result = []
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for begin in range(0, games+1, 12):
            ids = range(begin, min(begin+12, games+1))
            blocks = list(pool.map(lambda i: collect(folder, exe, i), ids))
            batch, _ = replay([path for paths,_ in blocks for path in paths])
            assert len(batch) == len(ids)*len(MODES)
            for offset, i in enumerate(ids):
                group = batch[offset*len(MODES):(offset+1)*len(MODES)]
                assert [r["mode"] for r in group] == MODES and all(int(r["id"]) == i for r in group)
                assert len({(r["opening"], r["opening_score"]) for r in group}) == 1
                for r in group:
                    r.update(blocks[offset][1][r["mode"]])
                result.extend(group)
            print(f"Verified {ids[-1]}/{games}", flush=True)
    return result


def verify_followup(folder, games):
    # 在首批 128 组之外，仅复测完整八项替换后均分差区间跨零的两种策略。
    result = []
    for begin in range(129, 129+games, 32):
        ids = range(begin, min(begin+32, 129+games))
        batch, _ = replay([folder / f"followup{i}.txt" for i in ids])
        assert len(batch) == len(ids)*len(FOLLOWUP)
        for offset,i in enumerate(ids):
            group = batch[offset*len(FOLLOWUP):(offset+1)*len(FOLLOWUP)]
            assert [r["mode"] for r in group] == FOLLOWUP and all(int(r["id"]) == i for r in group)
            assert len({(r["opening"], r["opening_score"]) for r in group}) == 1
        result.extend(batch)
    return result


def paired(a, b):
    # 同一首袋的差值整体重抽，负值表示 a 让 MAX 得到更低的分数。
    diff = [x-y for x,y in zip(a,b)]
    rng = random.Random(20261227)
    n = len(diff)
    samples = sorted(sum(rng.choices(diff, k=n))/n for _ in range(10000))
    return (mean(diff), sum(x<0 for x in diff), diff.count(0),
            sum(x>0 for x in diff), samples[250], samples[9749])


def summarize(rows, followup=False):
    if followup:
        for mode in ("rollout", "exact"):
            a, b = [[int(r["score"]) for r in rows if r["mode"] == name]
                    for name in (mode+"_max", mode)]
            print(f"{mode}: original={mean(b):.2f} max={mean(a):.2f}",
                  "difference, lower/tied/higher, 95% interval", paired(a,b))
        return
    print("mode  empty  average  median  no_drops  lines  pieces  first_lines  first_gap  wins")
    points = {}
    for mode in MODES:
        empty, *games = [r for r in rows if r["mode"] == mode]
        points[mode] = [int(r["score"]) for r in games]
        fields = ["score_without_drops", "lines", "pieces", "first_lines", "gap_lower"]
        print(f"{mode:14} {empty['score']:>6} {mean(points[mode]):9.2f} {median(points[mode]):7.1f}",
              *(f"{mean(int(r[k]) for r in games):8.3f}" for k in fields),
              sum(r["result"] == "won" for r in games))
        if mode == "gap":
            print("Plans, certified, sum of lower and upper bounds:",
                  *(sum(int(r[k]) for r in games) for k in ("plans","certified","lower_sum","upper_sum")))
    print("a minus b                  mean   lower  tied  higher  bootstrap 95% interval")
    pairs = [(m+tag, m) for tag in ("_max", "_board") for m in BASE]
    pairs += [("gap", "exact"), ("gap", "hybrid"), ("hybrid", "exact")]
    for a,b in pairs:
        d, lo, eq, hi, left, right = paired(points[a], points[b])
        print(f"{a:14} {b:8} {d:9.2f} {lo:6} {eq:5} {hi:6}  [{left:.2f}, {right:.2f}]")


def run(folder, args):
    exe = compile_trace(folder)

    def simulate(job):
        i, group = job
        with (folder / f"{group}{i}.txt").open("wb") as dest:
            subprocess.run([exe, str(i), str(i), group], check=True, stdout=dest)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        jobs = ([(i, "followup") for i in range(129, 129+args.games)] if args.followup
                else [(i,g) for i in range(args.games+1) for g in GROUPS])
        for n,_ in enumerate(pool.map(simulate, jobs), 1):
            if n % 32 == 0:
                print(f"Simulated {n}/{len(jobs)} batches", flush=True)
    rows = (verify_followup(folder, args.games) if args.followup
            else verify(folder, exe, args.games, args.jobs))
    if args.output:
        write_csv(args.output, rows)
    summarize(rows, args.followup)


def write_csv(path, rows):
    with path.open("w", encoding="utf-8", newline="") as dest:
        writer = csv.DictWriter(dest, fieldnames=list(dict.fromkeys(k for r in rows for k in r)))
        writer.writeheader()
        writer.writerows(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--games", type=int, default=4, help="配对首袋数，另测空盘")
    parser.add_argument("--jobs", type=int, default=4, help="并发进程数")
    parser.add_argument("--followup", action="store_true", help="复测 Rollout 和 Exact，从编号 129 开始，无空盘")
    parser.add_argument("--output", type=Path, help="保存逐局 CSV")
    args = parser.parse_args()
    if args.games < 1 or args.jobs < 1:
        parser.error("games 和 jobs 必须大于 0")
    with tempfile.TemporaryDirectory() as temp:
        run(Path(temp), args)
