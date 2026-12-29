"""AI 辅助编写。只诊断复盘收益，不更新权重。用 --out 指定独立结果目录。"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path
import statistics
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
FEATURES = ("landing", "eroded", "rows", "columns", "holes", "wells", "depth", "hole_rows")
METHODS = ("all", "top6", "mix", "random6")


def read_game(path, window=21):
    """严格读取单局记录，拒绝中断的实验和缺失的配对分支。"""
    rows = path.read_text(encoding="ascii").splitlines()
    if not rows or not rows[0].startswith("G ") or not rows[-1].startswith("C "):
        raise ValueError(f"不完整的复盘记录 {path}")
    _, index, opening, lines, locks = rows[0].split()
    _, placed, plans, calls = rows[-1].split()
    game = dict(id=int(index), opening=opening, lines=int(lines), locks=int(locks),
                simulated_locks=int(placed), plans=int(plans), max_calls=int(calls))
    points = []
    for line in rows[1:-1]:
        tag, *t = line.split()
        if tag == "S":
            back, before, piece, bag, board = t
            point = dict(back=int(back), before=int(before), piece=piece, bag=bag, board=board,
                         moves=[], pairs={})
            points.append(point)
        elif tag == "A":
            rank, rotation, x, y, mix, random, dead, lines, locks = map(int, t[:9])
            if rank != len(point["moves"]) or len(t[9:]) != len(FEATURES):
                raise ValueError("落点序号或特征不完整")
            point["moves"].append(dict(rank=rank, pose=f"{rotation}/{x}/{y}", mix=mix,
                                       random6=random, dead=dead, end=(lines, locks),
                                       features=tuple(map(float, t[9:]))))
        elif tag == "N":
            best, a, b = t
            point["excluded"] = {a, b}
            point["winner"] = int(best)
        elif tag == "P":
            rank, piece, lines, locks = t
            pair = point["pairs"].setdefault(int(rank), {})
            if piece in pair:
                raise ValueError("重复的强制发块")
            pair[piece] = int(lines), int(locks)
        else:
            raise ValueError(f"不认识的记录 {tag}")
    expected = 0 if game["lines"] >= 150 else min(window, game["locks"] - 7)
    if [p["back"] for p in points] != list(range(1, expected+1)):
        raise ValueError("复盘窗口不完整")
    for p in points:
        if p["moves"][0]["end"] != (game["lines"], game["locks"]):
            raise ValueError("原落点未能复现整局")
        for pair in p["pairs"].values():
            if sorted(pair) != sorted(set(p["bag"]) - p.get("excluded", set())):
                raise ValueError("强制下一块与剩余袋不一致")
    return game, points


def verify(base, alt):
    """已在自然对抗中胜出的落点。只有一条合法续路时无法独立检验。"""
    if base.keys() != alt.keys() or not base:
        raise ValueError("缺少相同下一块的对照")
    n = len(base)
    gains = [alt[c][0] - base[c][0] for c in base]
    life = statistics.mean(alt[c][1] - base[c][1] for c in base)
    delta = statistics.mean(gains)
    positive = sum(d > 0 for d in gains) / n
    wins = sum(base[c][0] < 150 <= alt[c][0] for c in base)
    if n == 1:
        status, reward = "single", None
    elif wins * 2 > n:
        status, reward = "win", 1.0
    elif delta >= 1:
        status, reward = "lines", min(delta / 4, 1) * positive
    elif delta == 0 and life >= 7:
        status, reward = "life", 0.1
    else:
        status, reward = "reject", 0.0
    return dict(status=status, delta=delta, positive=positive, life_delta=life, reward=reward)


def compare(game, p):
    original, *others = p["moves"]
    # end 按累计消行、锁定数排序。达到 150 行必然优先于未通关。
    best = max(m["end"] for m in p["moves"])
    before_locks = game["locks"] - p["back"]
    selections = (others, others[:6], [m for m in others if m["mix"]],
                  [m for m in others if m["random6"]])
    for mode, chosen in zip(METHODS, selections):
        if mode != "all" and len(chosen) != min(6, len(others)):
            raise ValueError("抽样落点数不对")
        winner = max([original] + chosen, key=lambda m: m["end"])
        rank = winner["rank"]
        gain = winner["end"][0] - game["lines"]
        life = winner["end"][1] - game["locks"]
        # 成本按每个方法单独运行时的逻辑落块数计算，复用已知原局，改放的那块也计入。
        trials = sum(m["end"][1] - before_locks for m in chosen)
        extra = 0
        check = dict(status="none", delta=None, positive=None, life_delta=None, reward=None)
        if rank:
            base, alt = p["pairs"][0], p["pairs"][rank]
            check = verify(base, alt)
            extra = sum(k - before_locks - 1 for pair in (base, alt) for _, k in pair.values())
            # 自然对抗没多消行时，不能只凭强制改发后的收益给消行奖励。
            if gain == 0 and (life < 7 or check["status"] != "life"):
                check.update(status="reject", reward=0.0)
            if winner["end"][0] >= 150 and winner["end"][1] == before_locks + 1:
                # 已当场通关，后续的强制块对替代分支无效。
                check = dict(status="immediate_win", delta=None, positive=None,
                             life_delta=None, reward=1.0)
        diff = [b-a for a, b in zip(original["features"], winner["features"])]
        yield dict(id=game["id"], back=p["back"], piece=p["piece"], bag=p["bag"],
                   mode=mode, tried=len(chosen), rank=rank, original=original["pose"], pose=winner["pose"],
                   best_gain=best[0]-game["lines"], gain=gain, life=life,
                   hit=int(winner["end"] == best), search_locks=trials, check_locks=extra,
                   **check, **dict(zip(FEATURES, diff)))


def ratio(a, b):
    return round(a / b, 5) if b else None


def summarize(rows):
    opportunities = [r for r in rows if r["best_gain"] > 0]
    gains = [r for r in opportunities if r["gain"] > 0]
    checked = [r for r in gains if r["status"] not in ("single", "immediate_win")]
    passed = [r for r in checked if r["status"] in ("lines", "win")]
    cost = sum(r["search_locks"] + r["check_locks"] for r in rows)
    return dict(positions=len(rows), tried=sum(r["tried"] for r in rows),
                opportunities=len(opportunities), improved=len(gains),
                hit_rate=ratio(sum(r["hit"] for r in opportunities), len(opportunities)),
                retained=ratio(sum(r["gain"] for r in rows), sum(r["best_gain"] for r in rows)),
                mean_gain=ratio(sum(r["gain"] for r in gains), len(gains)),
                immediate=sum(r["status"] == "immediate_win" for r in gains),
                single=sum(r["status"] == "single" for r in gains), checked=len(checked), passed=len(passed),
                pass_rate=ratio(len(passed), len(checked)),
                plus2_checked=sum(r["gain"] >= 2 for r in checked),
                plus2_passed=sum(r["gain"] >= 2 for r in passed),
                mean_verified_gain=ratio(sum(r["delta"] for r in passed), len(passed)),
                majority=sum(r["positive"] > 0.5 for r in passed),
                games_with_pass=len({r["id"] for r in passed}),
                weak_life=sum(r["status"] == "life" for r in rows),
                logical_locks=cost, locks_per_pass=ratio(cost, len(passed)))


def adaptive(rows):
    """只有前 14 个位置未找到通过复验的消行改进，才检查前 15 至 21 块。"""
    solved = {r["id"] for r in rows if r["back"] <= 14 and r["gain"] > 0
              and r["status"] in ("lines", "win", "immediate_win")}
    return [r for r in rows if r["back"] <= 14 or r["id"] not in solved]


def save(path, data):
    with path.open("w", newline="", encoding="utf-8") as f:
        if data:
            writer = csv.DictWriter(f, fieldnames=list(data[0]))
            writer.writeheader()
            writer.writerows(data)


def analyze(folder, ids):
    games, decisions, pairs = [], [], []
    for i in ids:
        game, points = read_game(folder / f"{i}.txt")
        if game["id"] != i:
            raise ValueError("开局编号不符")
        games.append(game)
        for p in points:
            decisions.extend(compare(game, p))
            for rank, by_piece in p["pairs"].items():
                if not rank:
                    continue
                for piece, (lines, locks) in by_piece.items():
                    base_lines, base_locks = p["pairs"][0][piece]
                    pairs.append(dict(id=i, back=p["back"], rank=rank, next_piece=piece,
                                      base_lines=base_lines, alt_lines=lines,
                                      base_locks=base_locks, alt_locks=locks))
    stats, features, fallback = [], [], []
    for mode in METHODS:
        rows = [r for r in decisions if r["mode"] == mode]
        for lo, hi in ((1, 7), (8, 14), (15, 21), (1, 14), (1, 21)):
            group = [r for r in rows if lo <= r["back"] <= hi]
            stats.append(dict(mode=mode, first=lo, last=hi, **summarize(group)))
        selected = adaptive(rows)
        extended = {r["id"] for r in selected if r["back"] > 14}
        fallback.append(dict(mode=mode, extended_games=len(extended), **summarize(selected)))
        strong = [r for r in rows if r["gain"] > 0 and r["status"] in ("win", "lines")]
        for key in FEATURES:
            features.append(dict(mode=mode, feature=key, n=len(strong),
                                 lower=sum(r[key] < 0 for r in strong),
                                 higher=sum(r[key] > 0 for r in strong),
                                 mean_delta=ratio(sum(r[key] for r in strong), len(strong))))
        print(mode, stats[-1], flush=True)
    save(folder / "games.csv", games)
    save(folder / "decisions.csv", decisions)
    save(folder / "pairs.csv", pairs)
    save(folder / "windows.csv", stats)
    save(folder / "adaptive.csv", fallback)
    save(folder / "features.csv", features)


def run(args):
    ids = range(args.start, args.start + args.games)
    if not args.summarize:
        args.out.mkdir(parents=True, exist_ok=True)
        if any(args.out.glob("[0-9]*.txt")):
            raise FileExistsError("已有同名记录，请另选输出目录，或加 --summarize 重新汇总")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "replay_probe.exe"
            src = [f"core/{m}.cpp" for m in ("planner", "rules", "reach", "eval", "search")]
            subprocess.run(["g++", "-O3", "-Wall", "-Wextra", "-std=c++17",
                            "tests/replay_probe.cpp", *src, "-o", exe], cwd=ROOT, check=True)

            def simulate(i):
                path = args.out / f"{i}.txt"
                cmd = [exe, str(i), str(args.seed), *map(str, args.weights or [])]
                with path.open("xb") as f:
                    subprocess.run(cmd, stdout=f, check=True)
                print(f"finished {i}", flush=True)

            start = time.perf_counter()
            with ThreadPoolExecutor(args.jobs) as pool:
                list(pool.map(simulate, ids))
            elapsed = time.perf_counter() - start
            print(f"simulation {elapsed:.2f}s")
            save(args.out / "run.csv", [dict(start=args.start, games=args.games, jobs=args.jobs,
                 seed=args.seed, weights=" ".join(map(str, args.weights or [])) or "default",
                 seconds=round(elapsed, 3))])
    analyze(args.out, ids)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--games", type=int, default=1)
    parser.add_argument("--start", type=int, default=1)
    parser.add_argument("--seed", type=int, default=20261228)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--weights", nargs=8, type=float, help="按 eval.h 的顺序传入八项权重")
    parser.add_argument("--summarize", action="store_true", help="复用指定编号的原始记录")
    options = parser.parse_args()
    if min(options.start, options.jobs, options.games) < 1 or not 0 <= options.seed < 2**32:
        parser.error("start、jobs、games 应为正数，seed 应为无符号 32 位整数")
    run(options)
