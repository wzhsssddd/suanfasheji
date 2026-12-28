// reach.h — 用 BFS 找出方块所有能锁定的落点
//
// 把方块的每个姿态 (朝向 r, x, y) 看作图上的一个点，每种操作看作一条边，
// 从出生姿态出发做广度优先搜索，所有"已经落地"的姿态就是可以锁定的落点。
// 这样能找到塞缝（tuck）和 T-spin 这类从正上方直接落不进去的位置。
//
// 简化：不模拟自动下落和锁定延迟（网页最多重置 15 次），假设玩家有足够时间操作。

#pragma once

#include <vector>

#include "rules.h"

namespace reach {

// 玩家的操作，即 BFS 图中的边
enum class Move {
    Left,       // 左移一格
    Right,      // 右移一格
    Down,       // 下移一格
    Drop,       // 一直下移到底，但不锁定（相当于按住软降）
    RotateCW,   // 顺时针旋转（含踢墙）
    RotateCCW,  // 逆时针旋转（含踢墙）
};

struct Placement {
    rules::Pose pose;  // 锁定时的姿态
    int steps;         // 从出生到这里最少需要几步操作（不含最后的锁定）
};

// 某种方块在当前盘面上所有能锁定的落点。
// 占据格子完全相同的落点只保留一个（步数最少的）；出生位置被挡住时返回空列表。
// 顺序：按步数从少到多。
std::vector<Placement> findPlacements(const rules::Board& board, int type);

// 从出生位置到 target 的最短操作序列。执行完后方块停在 target，再按硬降即可锁定。
// target 也可以是占据格子相同的另一个姿态（例如 I 块转 180°）。到不了返回 false。
bool findPath(const rules::Board& board, int type, const rules::Pose& target, std::vector<Move>& path);

}  // namespace reach
