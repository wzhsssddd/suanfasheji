#include "search.h"

#include <algorithm>
#include <stdexcept>

namespace search {
namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr int kGoalLines = 150;  // 与网页 lock() 的通关条件一致

// 按值传给子节点。子节点收紧的界限只对该分支有效。
struct Window {
    double alpha = -kInfinity;  // MAX 已有选择能保证的下界
    double beta = kInfinity;    // MIN 已有选择能保证的上界
};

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
Choice maximize(const rules::Board& board, int type, Window window, SearchStats* stats,
                Evaluate evaluate) {
    Choice best;
    if (stats) ++stats->bfsCalls;
    for (const auto& placement : reach::findPlacements(board, type)) {
        if (stats) ++stats->simulatedMoves;
        const auto result = eval::simulateMove(board, placement.pose);
        const double value = evaluate(result, window);
        // BFS 已按操作步数排序。即使所有落点都必死，也保留第一个可达落点。
        if (!best.placement || value > best.value) best = {placement, value};
        // 玩家能拿到至少 beta 分，发块方已有更好或同分的选择。
        window.alpha = std::max(window.alpha, best.value);
        if (window.alpha >= window.beta) break;
    }
    return best;
}

DealerChoice minimize(const rules::Board& board, const bag::Bag& pieces, int lines,
                      int depth, const eval::Weights& weights, Window window, SearchStats* stats) {
    const auto candidates = pieces.candidates();
    // 即使每种块都能让玩家立即通关，也要返回袋内的合法方块。
    DealerChoice worst{candidates.front(), kInfinity};
    for (auto piece : candidates) {
        auto next = pieces;
        next.take(piece);  // 只修改分支副本，取走最后一块会自动补袋
        const Context context{lines, next.candidates()};
        const auto evaluate = [&](const eval::MoveResult& move, Window child) {
            if (depth == 1) return leafValue(move, context, weights);
            if (auto end = terminalValue(move, context)) return *end;
            // 一次发块、落块都完成后才减深度。中间盘面不累加分数。
            return minimize(move.after, next, lines + move.clearedLines, depth - 1,
                            weights, child, stats).value;
        };
        const auto best = maximize(board, piece, window, stats, evaluate);
        if (best.value < worst.value) worst = {piece, best.value};
        // 发块方能把分数压到 alpha 以下或相等，玩家已有不差的落点。
        window.beta = std::min(window.beta, worst.value);
        if (window.alpha >= window.beta) break;
    }
    return worst;
}

}  // namespace

double leafValue(const eval::MoveResult& result, const Context& context,
                 const eval::Weights& weights) {
    if (auto end = terminalValue(result, context)) return *end;
    return eval::score(result, weights);
}

Choice bestPlacement(const rules::Board& board, int type, const Context& context,
                     const eval::Weights& weights) {
    return maximize(board, type, {}, nullptr, [&](const eval::MoveResult& move, Window) {
        return leafValue(move, context, weights);
    });
}

DealerChoice minimax(const rules::Board& board, const bag::Bag& pieces, int lines,
                     int depth, const eval::Weights& weights, SearchStats* stats) {
    if (depth < 1) throw std::invalid_argument("搜索深度至少为 1 回合");
    if (stats) *stats = {};
    return minimize(board, pieces, lines, depth, weights, {}, stats);
}

}  // namespace search
