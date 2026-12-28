// Minimax 的一回合包括发块方选块（MIN）和玩家选可达落点（MAX）。
#pragma once

#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

#include "bag.h"
#include "eval.h"
#include "reach.h"

namespace search {

struct Context {
    int lines = 0;  // 落块前累计消行数
    // 下一次出生已确定时只填队首块。无预览时填发块方届时能选的块。
    // 留空表示未知，跳过下一块出生检查。
    std::vector<rules::Piece> nextCandidates;
};

struct Choice {
    std::optional<reach::Placement> placement;  // 当前块无法出生时为空
    double value = -std::numeric_limits<double>::infinity();
};

// 先检查锁定出界、通关、下一块出生，再对普通局面使用九特征评分。
double leafValue(const eval::MoveResult& result, const Context& context,
                 const eval::Weights& weights = {});

// 只考虑当前块，不模拟暂存。平分时优先 BFS 步数少的落点。
Choice bestPlacement(const rules::Board& board, int type, const Context& context = {},
                     const eval::Weights& weights = {});

struct DealerChoice {
    rules::Piece piece;
    double value;  // 仍用玩家视角，越低对发块方越好
};

// 只统计本次搜索实际执行的工作，便于与完整枚举对比。
struct SearchStats {
    std::size_t bfsCalls = 0;        // 为候选形状生成落点的次数
    std::size_t simulatedMoves = 0;  // 实际模拟的落点数，包含中间回合
    std::size_t orderingScores = 0;  // 中间回合为落点排序计算的单步评分次数
};

// 无预览、无暂存。pieces 是发块前的非空袋，平分时按 IJLOSTZ 顺序选择。
// depth 为要模拟的完整回合数，至少为 1。非空 stats 在搜索开始时清零。
DealerChoice minimax(const rules::Board& board, const bag::Bag& pieces, int lines,
                     int depth, const eval::Weights& weights = {}, SearchStats* stats = nullptr);

inline DealerChoice worstPiece(const rules::Board& board, const bag::Bag& pieces, int lines,
                               const eval::Weights& weights = {}) {
    return minimax(board, pieces, lines, 1, weights);
}

}  // namespace search
