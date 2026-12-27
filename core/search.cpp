#include "search.h"

#include <stdexcept>

namespace search {
namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr int kGoalLines = 150;  // 与网页 lock() 的通关条件一致

// 所有回合使用相同的终局判定，普通局面留给调用方继续搜索或评分。
std::optional<double> terminalValue(const eval::MoveResult& result, const Context& context) {
    if (result.lockOut) return -kInfinity;
    if (context.lines + result.clearedLines >= kGoalLines) return kInfinity;
    for (auto type : context.nextCandidates) {
        if (!rules::fits(result.after, rules::spawnPose(type))) return -kInfinity;
    }
    return std::nullopt;
}

// MAX 只负责选择落点。evaluate 决定落地以后看当前得分还是下一回合。
template <class Evaluate>
Choice maximize(const rules::Board& board, int type, Evaluate evaluate) {
    Choice best;
    for (const auto& placement : reach::findPlacements(board, type)) {
        const auto result = eval::simulateMove(board, placement.pose);
        const double value = evaluate(result);
        // BFS 已按操作步数排序。即使所有落点都必死，也保留第一个可达落点。
        if (!best.placement || value > best.value) best = {placement, value};
        if (value == kInfinity) break;
    }
    return best;
}

}  // namespace

double leafValue(const eval::MoveResult& result, const Context& context,
                 const eval::Weights& weights) {
    if (auto end = terminalValue(result, context)) return *end;
    return eval::score(result, weights);
}

Choice bestPlacement(const rules::Board& board, int type, const Context& context,
                     const eval::Weights& weights) {
    return maximize(board, type, [&](const eval::MoveResult& move) {
        return leafValue(move, context, weights);
    });
}

DealerChoice minimax(const rules::Board& board, const bag::Bag& pieces, int lines,
                     int depth, const eval::Weights& weights) {
    if (depth < 1) throw std::invalid_argument("搜索深度至少为 1 回合");
    const auto candidates = pieces.candidates();
    // 即使每种块都能让玩家立即通关，也要返回袋内的合法方块。
    DealerChoice worst{candidates.front(), kInfinity};
    for (auto piece : candidates) {
        auto next = pieces;
        next.take(piece);  // 只修改分支副本，取走最后一块会自动补袋
        const Context context{lines, next.candidates()};
        const auto best = maximize(board, piece, [&](const eval::MoveResult& move) {
            if (depth == 1) return leafValue(move, context, weights);
            if (auto end = terminalValue(move, context)) return *end;
            // 一次发块、落块都完成后才减深度。中间盘面不累加分数。
            return minimax(move.after, next, lines + move.clearedLines, depth - 1, weights).value;
        });
        if (best.value < worst.value) worst = {piece, best.value};
        if (worst.value == -kInfinity) break;
    }
    return worst;
}

}  // namespace search
