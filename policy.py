"""课程项目的发块接口。此文件由 AI 辅助编写。

choose_piece 把网页传来的局面转发给 C++ 发块程序 dealer.exe（源码 core/dealer.cpp），
再把它选出的方块交回网页。支持 Minimax 对抗搜索和按剩余份数随机抽取。
"""

import atexit
import os
from pathlib import Path
import subprocess
import threading

DEALER_MODE = "minimax"
COMMANDS = {"minimax": "MIN_K", "random": "DEAL_K"}
# 只控制随机模式的预览数。对抗模式在每次需要新块时才发块，禁用预览与暂存。
PREVIEW_COUNT = 5
# 网页开局时的默认值。0 无约束，1 七袋，2 十四袋，以此类推。
BAG_K = 1
TYPES = tuple("IJLOSTZ")
MAX_K = 10  # 与 core/bag.h 的 kMaxK 保持一致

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
    board = _encode_board(state["board"])
    counts = " ".join(map(str, state["bagCounts"]))
    command = COMMANDS[state["dealerMode"]]
    request = f'{command} {state["bagK"]} {state["lines"]} {counts} {board}'
    if state["dealerMode"] == "minimax":
        request += f' {state.get("depth", 1)}'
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
