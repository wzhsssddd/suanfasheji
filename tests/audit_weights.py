"""AI 辅助编写。单项回退审查、随机起点和共同计算预算的离线对照。"""

import argparse
import csv
import json
import math
from pathlib import Path
import random
import tempfile

import numpy as np

from learn_weights import STEPS, fit, paired, proposal, scores, final_test, random_baseline
from replay_probe import FEATURES, save
from weight_games import BASE, Games, PIECES, split_openings

SEEDS = (20261230, 20261231, 20270101)
METHODS = ("base", "random", "replay", "audit", "hybrid")


def partitions(seeds, exclude):
    """每个种子使用独立的排列，同种子下所有方法共用同批开局。"""
    if len(set(seeds)) != len(seeds):
        raise ValueError("种子必须互不重复")
    used = set(exclude)
    if any("".join(sorted(b)) != PIECES for b in used):
        raise ValueError("排除清单每行应为七个形状的一种排列")
    # 上轮 learn_weights.py 的 628 个首袋，含当时的抽样对照和终测。
    for bags in split_openings(20261229, 3).values():
        used.update(bags)
    result = {}
    for seed in seeds:
        g = split_openings(seed, 6, used)
        del g["pilot"]
        used.update(b for group in g.values() for b in group)
        # 复用分组器取三个互斥的 64 局分组，均只用于审查。
        rest = split_openings(seed, 1, used)
        for j, key in enumerate(("test", "select0", "confirm0")):
            g[f"audit{j}"] = rest[key]
            used.update(rest[key])
        result[seed] = g
    return result


def audit(old, candidate, evaluate):
    """八个回退版本都从同一完整候选出发，只检查平均收益最大的那个。"""
    full = evaluate("full", candidate)
    comparisons = []
    for i, name in enumerate(FEATURES):
        restored = candidate.copy()
        restored[i] = old[i]
        results = evaluate(name, restored)
        gain, se = paired(results, full)
        comparisons.append(dict(feature=name, old=float(old[i]), proposed=float(candidate[i]),
                                full=float(np.mean(full)), reverted=float(np.mean(results)),
                                gain=gain, se=se, chosen=False))
    # 同收益按 eval.h 顺序取第一项。第一名不过门槛时不递补。
    k = max(range(len(FEATURES)), key=lambda i: comparisons[i]["gain"])
    best = comparisons[k]
    chosen = candidate.copy()
    if best["gain"] > best["se"]:
        chosen[k] = old[k]
        best["chosen"] = True
    return chosen, comparisons


def batch(sim, groups, method, index, old, scale, reviewed):
    tag = f"{method}_{index+1}"
    records = sim.run(tag + "_train", groups[f"train{index}"], old, "train")
    direction, n = fit([p for _, points in records for p in points])
    candidates = []
    for rate in STEPS:
        step = rate * scale
        w = proposal(old, direction, step)
        values = scores(sim, f"{tag}_step{step}", groups[f"select{index}"], w)
        candidates.append(dict(method=method, batch=index+1, step=step, mean=float(np.mean(values)),
                               **dict(zip(FEATURES, w))))
    winner = max(candidates, key=lambda c: c["mean"])
    candidate = np.array([winner[k] for k in FEATURES])
    review, reverted = [], ""
    if reviewed:
        def evaluate(label, weights):
            return scores(sim, tag + "_audit_" + label, groups[f"audit{index}"], weights)
        candidate, review = audit(old, candidate, evaluate)
        for row in review:
            row.update(method=method, batch=index+1)
            if row["chosen"]:
                reverted = row["feature"]
    current = scores(sim, tag + "_before", groups[f"confirm{index}"], old)
    after = scores(sim, tag + "_after", groups[f"confirm{index}"], candidate)
    gain, se = paired(after, current)
    accepted = gain > se
    kept = candidate if accepted else old
    record = dict(method=method, batch=index+1, positions=n, step=winner["step"],
                  reverted=reverted, before=float(np.mean(current)), after=float(np.mean(after)),
                  gain=gain, se=se, accepted=accepted, **dict(zip(FEATURES, kept)))
    return kept, record, candidates, review


def totals(sim, start=0):
    return sum(c["locks"] for c in sim.cost[start:])


def checkpoint(sim, folder, method, records, candidates, reviews):
    save(folder / f"{method}_history.csv", records)
    save(folder / f"{method}_steps.csv", candidates)
    if reviews:
        save(folder / f"{method}_audit.csv", reviews)
    save(folder / "cost.csv", sim.cost)
    save(folder / "outcomes.csv", sim.outcomes)


def learn(sim, folder, groups, method, initial, count, budget, start_cost=0):
    w, scale = np.array(initial), 1.
    start = len(sim.cost)
    records, trials, reviews = [], [], []
    for i in range(count):
        if STEPS[0]*scale < .01 or start_cost + totals(sim, start) >= budget:
            break
        w, row, candidates, changes = batch(sim, groups, method, i, w, scale, method != "replay")
        row["locks"] = start_cost + totals(sim, start)
        records.append(row)
        trials.extend(candidates)
        reviews.extend(changes)
        if not row["accepted"]:
            scale *= .5
        checkpoint(sim, folder, method, records, trials, reviews)
        print("decision", method, i+1, row["reverted"] or "-", row["gain"], row["se"],
              row["accepted"], row["locks"], flush=True)
    return within_budget(records, initial, budget)


def random_origin(sim, folder, groups, seed):
    """固定 31 组、每组 8 局，前四与原权重另打 48 局，计入混合组成本。"""
    start = len(sim.cost)
    w, trials = random_baseline(sim, groups, seed)
    save(folder / "origin.csv", trials)
    return np.array(w), totals(sim, start)


def random_search(sim, groups, seed, budget):
    """每轮 31 组初筛、前四复选，沿用同一套 8 + 48 开局。第一个池与混合起点相同。"""
    rng = random.Random(seed)
    start = len(sim.cost)
    best = np.array(BASE)
    best_score = np.mean(scores(sim, "rs_base", groups["random_confirm"], BASE))
    trials = []
    while True:
        pool = []
        for _ in range(31):
            i = len(trials)
            w = [b * math.exp(max(-1., min(1., rng.gauss(0, .4)))) for b in BASE]
            screen = scores(sim, f"rs_{i}", groups["random_screen"], w)
            if totals(sim, start) > budget:
                return best, trials
            row = dict(id=i, screen=float(np.mean(screen)), confirm="", locks="",
                       **dict(zip(FEATURES, w)))
            trials.append(row)
            pool.append(row)
        for row in sorted(pool, key=lambda r: -r["screen"])[:4]:
            w = [row[k] for k in FEATURES]
            confirm = scores(sim, f"rs_confirm_{row['id']}", groups["random_confirm"], w)
            if totals(sim, start) > budget:
                return best, trials
            row.update(confirm=float(np.mean(confirm)), locks=totals(sim, start))
            if row["confirm"] > best_score:
                best, best_score = np.array(w), row["confirm"]


def within_budget(records, initial, cap):
    """以完整验收为提交点。超过上限的批次不能影响终测权重。"""
    allowed = [r for r in records if r["locks"] <= cap]
    if not allowed:
        return np.array(initial), 0
    return np.array([allowed[-1][k] for k in FEATURES]), len(allowed)


def experiment(sim, folder, groups, seed, budget):
    """先完成审查及随机起点三批，再锁定四组训练结果，公共测试仅在最后打开。"""
    effort = []

    def account(name, start, completed):
        cost = sim.cost[start:]
        charged, calls = 0, 0
        for c in cost:
            if charged + c["locks"] > budget:
                break
            charged += c["locks"]
            calls += c["max_calls"]
        effort.append(dict(method=name, cap=budget, charged=charged, unused=budget-charged,
                           completed=completed, max_calls=calls,
                           seconds=sum(c["seconds"] for c in cost)))
    weights = {"base": BASE}
    start = len(sim.cost)
    weights["audit"], completed = learn(sim, folder, groups, "audit", BASE, 3, budget)
    account("audit", start, completed)

    start = len(sim.cost)
    origin, spent = random_origin(sim, folder, groups, seed)
    if spent >= budget:
        raise ValueError("预算不足以在随机起点搜索后继续复盘")
    weights["hybrid"], completed = learn(sim, folder, groups, "hybrid", origin, 3, budget, spent)
    account("hybrid", start, completed)
    print("review stage completed", seed, weights["hybrid"], flush=True)

    # 不审查时每批少 9×64 局，允许它继续使用同一预算。
    start = len(sim.cost)
    weights["replay"], completed = learn(sim, folder, groups, "replay", BASE, 6, budget)
    account("replay", start, completed)
    start = len(sim.cost)
    weights["random"], trials = random_search(sim, groups, seed, budget)
    account("random", start, completed=sum(r["confirm"] != "" for r in trials))
    save(folder / "random.csv", trials)
    save(folder / "effort.csv", effort)
    save(folder / "weights.csv", [dict(method=m, **dict(zip(FEATURES, w))) for m, w in weights.items()])
    final_test(sim, folder, groups["test"], weights)
    save(folder / "cost.csv", sim.cost)
    save(folder / "outcomes.csv", sim.outcomes)


def read_rows(path):
    with path.open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def summarize(folder, seeds):
    """从已锁定的终测逐局结果汇总，不调用模拟器。"""
    matches, means, pairs, effort, weights, history, reviews = [], [], [], [], [], [], []
    seen = set()
    for seed in seeds:
        sub = folder / str(seed)
        groups = json.loads((sub / "groups.json").read_text(encoding="utf-8"))
        starts = [b for bags in groups.values() for b in bags]
        if len(set(starts)) != len(starts) or seen.intersection(starts):
            raise ValueError(f"{seed} 首袋跨组重复")
        seen.update(starts)
        games = read_rows(sub / "test_games.csv")
        if len(games) != 64 or [r["opening"] for r in games] != groups["test"]:
            raise ValueError(f"{seed} 终测开局不完整或与分组不一致")
        for row in games:
            matches.append(dict(seed=seed, opening=row["opening"],
                                **{m: int(row[m]) for m in METHODS}))
        weights.extend(dict(seed=seed, **r) for r in read_rows(sub / "weights.csv"))
        # 一次模拟整组开局才知道锁定数，保留越过预算的实际开销。
        costs = read_rows(sub / "cost.csv")
        prefixes = {"random": ("rs_",), "hybrid": ("random", "confirm_random", "hybrid_"),
                    "replay": ("replay_",), "audit": ("audit_",)}
        limits = {}
        for r in read_rows(sub / "effort.csv"):
            method = r["method"]
            attempted = sum(int(c["locks"]) for c in costs if c["label"].startswith(prefixes[method]))
            limits[method] = int(r["completed"])
            effort.append(dict(seed=seed, **r, attempted=attempted,
                               discarded=attempted-int(r["charged"])))
        for name in ("replay", "audit", "hybrid"):
            history.extend(dict(seed=seed, eligible=int(r["batch"]) <= limits[name], **r)
                           for r in read_rows(sub / f"{name}_history.csv"))
            if name != "replay":
                reviews.extend(dict(seed=seed, eligible=int(r["batch"]) <= limits[name], **r)
                               for r in read_rows(sub / f"{name}_audit.csv"))
    if len({r["cap"] for r in effort}) != 1:
        raise ValueError("各组训练预算不一致")
    for seed in [*seeds, "all"]:
        rows = [r for r in matches if seed == "all" or r["seed"] == seed]
        lines = {m: np.array([r[m] for r in rows]) for m in METHODS}
        means.append(dict(seed=seed, games=len(rows), **{m: float(v.mean()) for m, v in lines.items()}))
        for i, a in enumerate(METHODS):
            for b in METHODS[:i]:
                delta = lines[a] - lines[b]
                gain, se = paired(lines[a], lines[b])
                pairs.append(dict(seed=seed, a=a, b=b, gain=gain, paired_se=se,
                                  ahead=int(sum(delta > 0)), tied=int(sum(delta == 0)),
                                  behind=int(sum(delta < 0))))
    for name, rows in (("matches", matches), ("means", means), ("pairs", pairs),
                       ("effort", effort), ("weights", weights), ("history", history),
                       ("reviews", reviews)):
        save(folder / f"{name}.csv", rows)
    print("mean lines", means[-1], flush=True)


def run(args):
    if not args.summarize:
        exclude = args.exclude.read_text(encoding="utf-8-sig").split() if args.exclude else []
        groups = partitions(args.seeds, exclude)
        args.out.mkdir(parents=True, exist_ok=True)
        config = dict(seeds=list(args.seeds), budget=args.budget, steps=list(STEPS),
                      base=list(BASE), exclude=sorted(set(exclude)))
        manifest = args.out / "config.json"
        if manifest.exists() and json.loads(manifest.read_text(encoding="utf-8")) != config:
            raise ValueError("参数已改变，请使用新的实验目录")
        manifest.write_text(json.dumps(config, indent=2), encoding="utf-8")
        for seed in args.seeds:
            sub = args.out / str(seed)
            sub.mkdir(exist_ok=True)
            path = sub / "groups.json"
            if path.exists() and json.loads(path.read_text(encoding="utf-8")) != groups[seed]:
                raise ValueError(f"{seed} 开局划分已改变，请使用新的实验目录")
            path.write_text(json.dumps(groups[seed], indent=2), encoding="utf-8")
            with tempfile.TemporaryDirectory() as tmp:
                sim = Games(sub, tmp, args.jobs, seed)
                experiment(sim, sub, groups[seed], seed, args.budget)
    summarize(args.out, args.seeds)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--seeds", type=int, nargs="+", default=SEEDS)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--budget", type=int, default=270000, help="每个种子每种方法的模拟锁定数上限")
    parser.add_argument("--exclude", type=Path, help="额外排除的历史首袋，每行一个排列")
    parser.add_argument("--summarize", action="store_true", help="只汇总已有终测，不训练或重测")
    options = parser.parse_args()
    if min(options.jobs, options.budget) < 1:
        parser.error("jobs 和 budget 必须为正数")
    run(options)
