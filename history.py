"""本机战绩（AI 辅助编写）。最近 20 局保留明细，历史累计只保留每种策略的合计。"""
from contextlib import closing
import sqlite3
import time
from uuid import UUID

import policy


LIMIT = 20


def _validate(data):
    if not isinstance(data, dict):
        raise ValueError("战绩格式无效")
    match_id = data.get("id")
    if not isinstance(match_id, str) or str(UUID(match_id)) != match_id:
        raise ValueError("对局编号无效")
    if data.get("strategy") not in tuple(policy.STRATEGIES):
        raise ValueError("策略无效")
    if policy.effective_mode(data["strategy"]) != data["strategy"]:
        raise ValueError("当前规则不支持该策略")
    policy.validate_k(data["strategy"], data.get("bagK", 1 if policy.USE_SEVEN_BAG else 0))
    for key, maximum in (("score", 2**31-1), ("lines", 153), ("pieces", 10000)):
        if type(data.get(key)) is not int or not 0 <= data[key] <= maximum:
            raise ValueError("成绩数值无效")
    if data.get("result") not in ("over", "won") or (data["lines"] >= 150) != (data["result"] == "won"):
        raise ValueError("只能记录正常结束或通关的对局")


class History:
    def __init__(self, path):
        self.path = path
        with closing(sqlite3.connect(path)) as db:
            db.executescript("""
                CREATE TABLE IF NOT EXISTS matches (
                    id TEXT UNIQUE NOT NULL, ended INTEGER NOT NULL, strategy TEXT NOT NULL,
                    result TEXT NOT NULL, score INTEGER NOT NULL, lines INTEGER NOT NULL,
                    pieces INTEGER NOT NULL
                );
                CREATE TABLE IF NOT EXISTS totals (
                    strategy TEXT PRIMARY KEY, games INTEGER NOT NULL, wins INTEGER NOT NULL,
                    score INTEGER NOT NULL, lines INTEGER NOT NULL, pieces INTEGER NOT NULL,
                    best INTEGER NOT NULL
                );
            """)

    def record(self, data):
        _validate(data)
        # 写入、累计、淘汰在同一个事务内。同局重复提交时不更新任何统计。
        row = dict(data, ended=int(time.time() * 1000), wins=int(data["result"] == "won"))
        # 沿用标准七袋的历史键，其他袋型单独累计，无须重建旧数据库。
        k = data.get("bagK", 1 if policy.USE_SEVEN_BAG else 0)
        if k != 1:
            row["strategy"] = f'{data["strategy"]}@{k}'
        with closing(sqlite3.connect(self.path)) as db, db:
            inserted = db.execute("""
                INSERT INTO matches (id, ended, strategy, result, score, lines, pieces)
                VALUES (:id, :ended, :strategy, :result, :score, :lines, :pieces)
                ON CONFLICT(id) DO NOTHING
            """, row)
            if not inserted.rowcount:
                return
            db.execute("""
                INSERT INTO totals (strategy, games, wins, score, lines, pieces, best)
                VALUES (:strategy, 1, :wins, :score, :lines, :pieces, :score)
                ON CONFLICT(strategy) DO UPDATE SET games = games + 1, wins = wins + :wins,
                    score = score + :score, lines = lines + :lines, pieces = pieces + :pieces,
                    best = MAX(best, :score)
            """, row)
            db.execute("""
                DELETE FROM matches WHERE rowid IN
                    (SELECT rowid FROM matches ORDER BY rowid DESC LIMIT -1 OFFSET ?)
            """, (LIMIT,))

    def snapshot(self):
        with closing(sqlite3.connect(self.path)) as db, db:
            db.row_factory = sqlite3.Row
            db.execute("BEGIN")
            rows = db.execute("SELECT ended, strategy, result, score, lines, pieces FROM matches ORDER BY rowid DESC")
            recent = [dict(row) for row in rows]
            totals = {row["strategy"]: dict(row) for row in db.execute("SELECT * FROM totals")}
            summary = db.execute("""
                SELECT strategy, COUNT(*) games, SUM(result='won') wins, SUM(score) score,
                       SUM(lines) lines, SUM(pieces) pieces, MAX(score) best
                FROM matches GROUP BY strategy
            """)
            return {"recent": recent, "totals": totals, "summary": {r["strategy"]: dict(r) for r in summary}}
