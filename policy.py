"""课程项目的发块接口。此示例由 AI 辅助编写，默认策略为随机七袋。"""

import random

# 标准模式预览五块。改为 0 后，游戏在真正需要新块时才调用 choose_piece。
PREVIEW_COUNT = 5
# 改为 False 后，每一步都可以从七种块中任选，允许连续发相同的块。
USE_SEVEN_BAG = True


def choose_piece(state: dict) -> str:
    """接收独立的局面快照，返回 remainingBag 中的一个字母。

    board[y][x] 为 0（空）或形状字母。x 从左往右，y 从上往下。
    前 hiddenRows 行为隐藏区，之后是玩家可见的 20 行。棋盘只含已锁定的块。
    active 是当前活动块或 None，next 是已承诺的预览序列，hold 是暂存块或 None。
    score、lines、level、combo、backToBack、canHold 也可直接读取。
    """
    candidates = state["remainingBag"]
    return random.choice(candidates)
