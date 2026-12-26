#include "search.h"

namespace search {

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr int kGoalLines = 150;  // 与网页 lock() 的通关条件一致

double leafValue(const eval::MoveResult& result, const Context& context,
                 const eval::Weights& weights) {
    if (result.lockOut) return -kInfinity;
    if (context.lines + result.clearedLines >= kGoalLines) return kInfinity;
    for (auto type : context.nextCandidates) {
        if (!rules::fits(result.after, rules::spawnPose(type))) return -kInfinity;
    }
    return eval::score(result, weights);
}

Choice bestPlacement(const rules::Board& board, int type, const Context& context,
                     const eval::Weights& weights) {
    Choice best;
    for (const auto& placement : reach::findPlacements(board, type)) {
        const auto result = eval::simulateMove(board, placement.pose);
        const double value = leafValue(result, context, weights);
        // BFS 已按操作步数排序。即使所有落点都必死，也保留第一个可达落点。
        if (!best.placement || value > best.value) best = {placement, value};
        if (value == kInfinity) break;
    }
    return best;
}

}  // namespace search
