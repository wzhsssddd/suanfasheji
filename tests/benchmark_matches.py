"""AI 辅助编写。复测网页发牌策略的整局得分和本机接口延时，不写入战绩。"""

import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
import io
import math
import os
from pathlib import Path
import statistics as stats
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import policy
import run

# 整局复核需要可重复的发块序列，随机模式不参与。多回合策略按需启用。
BASE_MODES = ("minimax", "rollout", "exact", "hybrid", "gap")


def replay(paths, origin=None):
    env = os.environ.copy()
    env.pop("MATCH_ORIGIN", None)
    if origin:
        env["MATCH_ORIGIN"] = origin
    result = subprocess.run(
        ["node", "tests/match_score.mjs", *paths], cwd=ROOT, env=env,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8",
    )
    if result.returncode:
        raise RuntimeError(result.stderr)
    return (list(csv.DictReader(io.StringIO(result.stdout))),
            list(csv.DictReader(io.StringIO(result.stderr))))


def measure(paths, scores, modes):
    # 启动独立的 /api/piece 服务。空盘兼作热身，不计入随机开局耗时。
    with run.ThreadingHTTPServer(("127.0.0.1", 0), run.GameHandler) as server:
        server.origin = f"http://127.0.0.1:{server.server_port}"
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            observed, times = replay(paths, server.origin)
        finally:
            server.shutdown()
            thread.join()
    if observed != scores[:len(paths)*len(modes)]:
        raise RuntimeError("接口对局与 C++ 模拟不符，请检查 dealer.exe 是否与源码一致")
    print("mode      requests   mean_ms  median_ms  p95_ms  first_med_ms  rest_med_ms")
    for mode in modes:
        rows = [r for r in times if r["id"] != "0" and r["mode"] == mode]
        first = [float(r["ms"]) for r in rows if r["bag_position"] == "1"]
        rest = [float(r["ms"]) for r in rows if r["bag_position"] != "1"]
        ms = sorted(first + rest)
        print(f"{mode:9} {len(ms):8} {stats.mean(ms):9.2f} {stats.median(ms):10.2f}"
              f" {ms[math.ceil(0.95*len(ms))-1]:7.2f} {stats.median(first):13.2f}"
              f" {stats.median(rest):12.2f}")


def benchmark(args, folder):
    modes = BASE_MODES + (("minimax2", "minimax3") if args.deep else ())
    exe = folder / ("match_trace.exe" if os.name == "nt" else "match_trace")
    core = [f"core/{name}.cpp" for name in ("planner", "rules", "reach", "eval", "search")]
    subprocess.run(["g++", "-O3", "-std=c++17", "tests/match_trace.cpp", *core, "-o", exe],
                   cwd=ROOT, check=True)

    def trace(i):
        path = folder / f"{i}.txt"
        with path.open("wb") as f:
            subprocess.run([exe, str(i), str(i), "deep" if args.deep else "live"], check=True, stdout=f)
        return path

    # 并行阶段只看分数，接口耗时单独串行测量。
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        paths = list(pool.map(trace, range(args.games+1)))
    scores = []
    for start in range(0, len(paths), 64):
        scores.extend(replay(paths[start:start+64])[0])
    count = len(modes)
    for i in range(args.games+1):
        group = scores[count*i:count*(i+1)]
        if ({r["mode"] for r in group} != set(modes)
                or {int(r["id"]) for r in group} != {i}
                or len({(r["opening"], r["opening_score"]) for r in group}) != 1):
            raise RuntimeError(f"第 {i} 组开局或策略不匹配")
    print(f"Paired openings: {args.games}. Empty-board games are separate.")
    print("mode      empty_score   mean_score   median_score   mean_lines   mean_pieces")
    for mode in modes:
        empty, *games = [r for r in scores if r["mode"] == mode]
        points = [int(r["score"]) for r in games]
        lines = stats.mean(int(r["lines"]) for r in games)
        pieces = stats.mean(int(r["pieces"]) for r in games)
        print(f"{mode:9} {empty['score']:>11} {stats.mean(points):12.2f}"
              f" {stats.median(points):14.1f} {lines:12.2f} {pieces:13.2f}")
    if args.latency:
        measure(paths[:args.latency+1], scores, modes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--games", type=int, default=4, help="随机首袋组数，另测空盘")
    parser.add_argument("--latency", type=int, default=1, help="前几组串行测延时，0 跳过")
    parser.add_argument("--jobs", type=int, default=4, help="对局模拟并发数")
    parser.add_argument("--deep", action="store_true", help="加入两回合和三回合 Minimax")
    args = parser.parse_args()
    if args.jobs < 1 or args.games < 1 or not 0 <= args.latency <= args.games:
        parser.error("需要 jobs ≥ 1，games ≥ 1，0 ≤ latency ≤ games")
    if args.latency and (policy.PREVIEW_COUNT != 0 or not policy.USE_SEVEN_BAG):
        parser.error("接口复测需要七袋模式和零预览")
    with tempfile.TemporaryDirectory() as temp:
        benchmark(args, Path(temp))
