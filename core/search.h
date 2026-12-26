// 单步搜索：给定当前块，在可达落点中选择对玩家最有利的一个。
#pragma once

#include <limits>
#include <optional>
#include <vector>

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

}  // namespace search
