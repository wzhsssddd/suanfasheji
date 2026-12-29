"""AI 辅助编写。训练玩家的八项权重，以知道当前权重的 Exact 为对手。"""

import argparse
import csv
import json
import math
from pathlib import Path
import random
import tempfile

import numpy as np

from replay_probe import FEATURES, read_game, save, verify
from weight_games import BASE, Games, PIECES, split_openings

STEPS = (0.10, 0.20, 0.30)


def unit(x):
    length = np.linalg.norm(x)
    if not np.isfinite(length):
        raise ValueError("非有限权重")
    return x / length if length > 1e-12 else np.zeros_like(x)


def proposal(weights, direction, step):
    """沿单位方向走旧向量长度的一定比例，再恢复原长度。"""
    if np.linalg.norm(direction) < 1e-12:
        return np.array(weights)
    return np.linalg.norm(weights) * unit(unit(weights) + step * unit(direction))


def fit(points, ridge=0.05):
    """各位置等权。去掉位置均值后拟合末局消行，最后将系数换回原特征单位。"""
    if not math.isfinite(ridge) or ridge <= 0:
        raise ValueError("ridge 必须为有限正数")
    xs, ys = [], []
    for point in points:
        # 锁定出界没有消行后盘面，simulateMove 此时也不会计算动作特征。
        moves = [m for m in point["moves"] if not m["dead"]]
        if len(moves) < 2:
            continue
        x = np.asarray([m["features"] for m in moves], dtype=float)
        y = np.asarray([m["end"][0] for m in moves], dtype=float)
        xs.append((x - x.mean(axis=0)) / math.sqrt(len(x)))
        ys.append((y - y.mean()) / math.sqrt(len(y)))
    if not xs:
        return np.zeros(8), 0
    x = np.concatenate(xs) / math.sqrt(len(xs))
    y = np.concatenate(ys) / math.sqrt(len(xs))
    scale = np.linalg.norm(x, axis=0)
    scale[scale < 1e-12] = 1
    x /= scale
    beta = np.linalg.solve(x.T @ x + ridge * np.eye(8), x.T @ y) / scale
    return beta, len(xs)


def difference(points):
    """旧法对照。排除两个自然下一块后，至少需要两种不同续路才能复验。"""
    diffs = []
    for p in points:
        base = p["moves"][0]
        best = max(p["moves"], key=lambda m: m["end"])
        if best["end"][0] <= base["end"][0]:
            continue
        if best["end"][0] >= 150 and best["end"][1] == p["lock_index"]:
            reward = 1.0
        else:
            if best["rank"] != p.get("winner"):
                raise ValueError("原公式对照需要 --paired 复盘记录")
            pairs = p["pairs"]
            if len(pairs.get(0, {})) < 2:
                continue
            reward = verify(pairs[0], pairs[best["rank"]])["reward"]
        if reward:
            diffs.append(reward * (np.array(best["features"]) - base["features"]))
    return (np.mean(diffs, axis=0), len(diffs)) if diffs else (np.zeros(8), 0)


def paired(a, b):
    delta = np.array(a, dtype=float) - np.array(b, dtype=float)
    return float(delta.mean()), float(delta.std(ddof=1) / math.sqrt(len(delta)))


def scores(games, label, bags, weights):
    return [g["lines"] for g, _ in games.run(label, bags, weights)]


def random_baseline(games, groups, seed):
    """31 组同号随机扰动，8 局筛前 4，再加原权重用另 48 局复选。"""
    rng = random.Random(seed)
    results = []
    for i in range(31):
        w = [b * math.exp(max(-1.0, min(1.0, rng.gauss(0, 0.4)))) for b in BASE]
        values = scores(games, f"random{i}", groups["random_screen"], w)
        results.append(dict(id=i, screen=float(np.mean(values)), confirm="", **dict(zip(FEATURES, w))))
    finalists = sorted(results, key=lambda r: -r["screen"])[:4]
    results.append(dict(id="base", screen="", confirm="", **dict(zip(FEATURES, BASE))))
    finalists.append(results[-1])
    for row in finalists:
        w = [row[k] for k in FEATURES]
        values = scores(games, f"confirm_random{row['id']}", groups["random_confirm"], w)
        row["confirm"] = float(np.mean(values))
    best = max(finalists, key=lambda row: row["confirm"])
    return [best[k] for k in FEATURES], results


def evaluate_batch(games, groups, index, name, old, direction, steps):
    """三个步长共用筛选开局。只有入选者进入下一批独立确认局。"""
    select, confirm = groups[f"select{index}"], groups[f"confirm{index}"]
    label = f"{name}_{index+1}"
    candidates = [proposal(old, direction, step) for step in steps]
    baseline = scores(games, label + "_old", select, old)
    trials = []
    for step, w in zip(steps, candidates):
        values = scores(games, f"{label}_{step}", select, w)
        change, se = paired(values, baseline)
        trials.append(dict(method=name, batch=index+1, step=step, old=float(np.mean(baseline)),
                           mean=float(np.mean(values)), change=change, se=se, **dict(zip(FEATURES, w))))
    # 相同均值优先小步长。独立确认集只允许评估这一个候选和当前权重。
    pick = max(range(len(steps)), key=lambda j: trials[j]["mean"])
    w = candidates[pick]
    current = scores(games, label + "_confirm_old", confirm, old)
    updated = scores(games, label + "_confirm_new", confirm, w)
    change, se = paired(updated, current)
    keep = change > se
    summary = dict(method=name, batch=index+1, step=steps[pick], screen=trials[pick]["change"],
                   old=float(np.mean(current)), candidate=float(np.mean(updated)),
                   change=change, se=se, accepted=keep)
    print("decision", summary, flush=True)
    return w if keep else old, trials, summary


def train(games, folder, groups, batches, ridge, methods):
    weights = {m: np.array(BASE) for m in methods}
    scale = {m: 1.0 for m in methods}
    history, trials = [], []
    for index in range(batches):
        shared = len(methods) == 2 and np.array_equal(*weights.values())
        for m in methods:
            if min(STEPS) * scale[m] < 0.01:
                continue
            mode = "paired" if m == "difference" or shared else "train"
            results = games.run(f"{m}_train{index+1}", groups[f"train{index}"], weights[m], mode)
            points = []
            for game, frames in results:
                for p in frames:
                    p["lock_index"] = game["locks"] - p["back"] + 1
                    points.append(p)
            direction, n = fit(points, ridge) if m == "ridge" else difference(points)
            steps = [s * scale[m] for s in STEPS]
            new, options, row = evaluate_batch(games, groups, index, m, weights[m], direction, steps)
            row.update(positions=n, cosine=float(unit(direction) @ unit(weights[m])),
                       **dict(zip(FEATURES, new)))
            if not row["accepted"]:
                scale[m] *= 0.5
            weights[m] = new
            trials.extend(options)
            history.append(row)
            save(folder / "candidates.csv", trials)
            save(folder / "history.csv", history)
            save(folder / "cost.csv", games.cost)
    return weights


def compare_sampling(games, folder, bags, pilot, ridge):
    """本项目首轮的 12 局全枚举记录中只改采样方式，固定步长 30%，不用终测开局。"""
    points = []
    for i in range(1, 13):
        game, frames = read_game(pilot / f"{i}.txt")
        if game["opening"] in bags:
            raise ValueError("复盘记录与采样对照开局重复")
        points.extend(frames[:14])
    full, _ = fit(points, ridge)
    for p in points:
        p["moves"] = [m for m in p["moves"] if m["mix"] or not m["rank"]]
    mix, _ = fit(points, ridge)
    weights = dict(base=BASE, full=proposal(BASE, full, .30), mix=proposal(BASE, mix, .30))
    values = {m: scores(games, "pilot_" + m, bags, w) for m, w in weights.items()}
    save(folder / "sampling.csv", [dict(opening=b, **{m: v[i] for m, v in values.items()})
                                    for i, b in enumerate(bags)])
    print("sampling cosine", float(unit(full) @ unit(mix)), "mix minus full",
          paired(values["mix"], values["full"]), flush=True)


def final_test(games, folder, bags, weights):
    """全部权重锁定后再打开测试集。结果不参与训练或筛选。"""
    lines = {name: scores(games, "test_" + name, bags, w) for name, w in weights.items()}
    save(folder / "test_games.csv", [dict(opening=bag, **{k: v[i] for k, v in lines.items()})
                                     for i, bag in enumerate(bags)])
    save(folder / "test_means.csv", [
        dict(method=k, mean=float(np.mean(v)), median=float(np.median(v)), wins=sum(x >= 150 for x in v))
        for k, v in lines.items()])
    comparisons = []
    for i, (a, results) in enumerate(lines.items()):
        for b in list(lines)[:i]:
            change, se = paired(results, lines[b])
            diff = np.subtract(results, lines[b])
            comparisons.append(dict(a=a, b=b, mean_a_minus_b=change, paired_se=se,
                                    ahead=int((diff > 0).sum()), tied=int((diff == 0).sum()),
                                    behind=int((diff < 0).sum())))
    save(folder / "test_pairs.csv", comparisons)


def run(args):
    exclude = set(args.exclude.read_text(encoding="utf-8-sig").split()) if args.exclude else set()
    if any("".join(sorted(p)) != PIECES for p in exclude):
        raise ValueError("排除清单每行应为七个形状的一种排列")
    groups = split_openings(args.seed, args.batches, exclude)
    methods = ("ridge", "difference") if args.method == "both" else (args.method,)
    folder = args.out
    folder.mkdir(parents=True, exist_ok=True)
    config = dict(seed=args.seed, batches=args.batches, methods=list(methods), ridge=args.ridge,
                  steps=STEPS, weights=BASE, groups=groups)
    manifest = folder / "config.json"
    settings = json.dumps(config, indent=2)
    if manifest.exists() and manifest.read_text(encoding="utf-8") != settings:
        raise ValueError("参数或数据划分变化，请另选结果目录")
    manifest.write_text(settings, encoding="utf-8")
    with tempfile.TemporaryDirectory() as tmp:
        games = Games(folder, tmp, args.jobs, args.seed)
        if args.pilot:
            compare_sampling(games, folder, groups["pilot"], args.pilot, args.ridge)
        weights = {"base": BASE}
        weights.update(train(games, folder, groups, args.batches, args.ridge, methods))
        if args.final:
            weights["random"], rows = random_baseline(games, groups, args.seed)
            save(folder / "random_candidates.csv", rows)
        save(folder / "weights.csv", [dict(method=k, **dict(zip(FEATURES, w))) for k, w in weights.items()])
        if args.final:
            final_test(games, folder, groups["test"], weights)
        save(folder / "outcomes.csv", games.outcomes)
        save(folder / "cost.csv", games.cost)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--seed", type=int, default=20261229)
    parser.add_argument("--batches", type=int, default=3)
    parser.add_argument("--ridge", type=float, default=0.05, help="组内标准化后的岭惩罚")
    parser.add_argument("--method", choices=("ridge", "difference", "both"), default="both")
    parser.add_argument("--exclude", type=Path, help="额外排除的历史首袋，每行一个排列")
    parser.add_argument("--pilot", type=Path, help="原 12 局复盘 txt 目录，额外比较全落点和 4+2")
    parser.add_argument("--final", action="store_true", help="锁定参数后比较随机搜索并打开最终测试集")
    options = parser.parse_args()
    if min(options.jobs, options.batches) < 1 or not math.isfinite(options.ridge) or options.ridge <= 0:
        parser.error("jobs、batches 和 ridge 必须为正数")
    run(options)
