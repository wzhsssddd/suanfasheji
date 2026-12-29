"""课程项目的发块接口。此文件由 AI 辅助编写。

choose_piece 把网页传来的局面转发给 C++ 发块程序 dealer.exe（源码 core/dealer.cpp），
再把它选出的方块交回网页。发块逻辑在 core/planner.cpp 中，玩家落点由 core/search.cpp 预测。
"""

import atexit
import os
from pathlib import Path
import subprocess
import threading

# 对抗策略默认无预览。随机发块保留五块预览。
PREVIEW_COUNT = 0
RANDOM_PREVIEW_COUNT = 5
# 兼容原来的全局无约束开关。True 时可在网页选择 0 至 10。
USE_SEVEN_BAG = True
BAG_K = 1
MAX_K = 10
TYPES = tuple("IJLOSTZ")
VARIABLE_BAG_MODES = ("minimax", "minimax2", "minimax3", "random")
# hybrid 跨袋复评，exact 当袋精确搜索，rollout 滚动规划，minimax 逐块基线，gap 最大化贪心损失。
DEALER_MODE = "exact"

STRATEGIES = {
    "minimax": "逐块对抗",
    "minimax2": "2 回合对抗",
    "minimax3": "3 回合对抗",
    "rollout": "滚动规划",
    "exact": "整袋搜索",
    "hybrid": "综合策略",
    "gap": "贪心损失",
    "random": "随机发块",
}


def effective_mode(selected=None):
    """网页和 C++ 使用同一套策略标识，保留旧调用的默认值。"""
    mode = DEALER_MODE if selected is None else selected
    if not isinstance(mode, str) or mode not in STRATEGIES:
        raise ValueError("未知的发块策略")
    return mode if USE_SEVEN_BAG or mode in VARIABLE_BAG_MODES else "minimax"


def validate_k(mode, k):
    if type(k) is not int or not 0 <= k <= MAX_K:
        raise ValueError(f"K 应为 0 到 {MAX_K} 的整数。")
    if not USE_SEVEN_BAG and k != 0:
        raise ValueError("当前配置只允许无约束发块。")
    if mode not in VARIABLE_BAG_MODES and k != 1:
        raise ValueError("整袋规划只支持标准七袋。")


def _encode_bag(state, k):
    # 网页按形状列出可选块，管道里每一份用一个字母表示。
    legal = state["remainingBag"]
    if not legal or any(c not in TYPES for c in legal) or len(set(legal)) != len(legal):
        raise ValueError("候选方块列表无效。")
    if "bagCounts" not in state and k <= 1:  # 兼容原七袋网页和实验回放
        counts = [int(c in legal) for c in TYPES]
    else:
        counts = state.get("bagCounts")
    if not isinstance(counts, list) or len(counts) != len(TYPES) or any(
        type(n) is not int or not (0 <= n <= k if k else n == 1) for n in counts
    ):
        raise ValueError("方块剩余数量无效。")
    if set(legal) != {c for c, n in zip(TYPES, counts) if n}:
        raise ValueError("候选方块与剩余数量不一致。")
    return "".join(c * n for c, n in zip(TYPES, counts))


_DEALER = Path(__file__).with_name("dealer.exe" if os.name == "nt" else "dealer")
_lock = threading.Lock()  # run.py 是多线程服务器，同一时间只允许一个请求使用管道
_process = None


def _start_dealer():
    if not _DEALER.exists():
        raise RuntimeError(f"找不到 {_DEALER.name}，请先运行 build.bat 编译 C++ 发块程序。")
    return subprocess.Popen(
        [str(_DEALER)],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        bufsize=1,
    )


def _ask_dealer(request):
    """发送一行请求并读取一行回复；若 C++ 进程已退出，重启后再试一次。"""
    global _process
    for _ in range(2):
        if _process is None or _process.poll() is not None:
            _process = _start_dealer()
        try:
            _process.stdin.write(request + "\n")
            _process.stdin.flush()
            reply = _process.stdout.readline()
        except OSError:
            reply = ""
        if reply:
            return reply.strip()
        _process = None
    raise RuntimeError("C++ 发块程序没有响应。")


def _encode_board(board):
    """40 × 10 的棋盘转成 400 个字符：'.' 为空，'#' 为已锁定的块。"""
    return "".join("#" if cell else "." for row in board for cell in row)


def choose_piece(state: dict) -> str:
    """接收独立的局面快照，返回 remainingBag 中的一个字母。

    board[y][x] 为 0（空）或形状字母。x 从左往右，y 从上往下。
    前 hiddenRows 行为隐藏区，之后是玩家可见的 20 行。棋盘只含已锁定的块。
    active 是当前活动块或 None，next 是已承诺的预览序列，hold 是暂存块或 None。
    score、lines、level、combo、backToBack、canHold 也可直接读取。
    """
    # 只使用当前已承诺的队列推演到新块生效时刻。Hold 变化会使旧计划失效。
    mode = effective_mode(state.get("dealerMode"))
    k = state.get("bagK", 1 if USE_SEVEN_BAG else 0)
    validate_k(mode, k)
    bag = _encode_bag(state, k)
    active = state.get("active")
    queue = ([active["type"]] if active else []) + list(state.get("next", []))
    hold = state.get("hold") or "-"
    lines = state.get("lines", 0)
    if any(p not in TYPES for p in queue) or hold not in tuple("-IJLOSTZ"):
        raise ValueError("方块类型无效")
    if type(lines) is not int or not 0 <= lines < 150:
        raise ValueError("累计消行数无效")
    request = (
        f"DEAL {bag} {_encode_board(state['board'])} {lines} "
        f"{''.join(queue) or '-'} {hold} {mode} {k}"
    )
    with _lock:
        reply = _ask_dealer(request)
    status, _, detail = reply.partition(" ")
    if status != "OK":
        raise RuntimeError(f"C++ 发块程序报错：{detail}")
    return detail


@atexit.register
def _stop_dealer():
    if _process is not None and _process.poll() is None:
        try:
            _process.stdin.write("QUIT\n")
            _process.stdin.flush()
            _process.wait(timeout=1)
        except (OSError, subprocess.TimeoutExpired):
            _process.kill()
