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

// 最后一回合直接按 BFS 顺序评分，达到 beta 就能省去其余落点的模拟和评分。
Choice maximizeLeaf(const rules::Board& board, int type, const Context& context,
                    const eval::Weights& weights, double beta, SearchStats* stats) {
    Choice best;
    if (stats) ++stats->bfsCalls;
    for (const auto& placement : reach::findPlacements(board, type)) {
        if (stats) ++stats->simulatedMoves;
        const auto result = eval::simulateMove(board, placement.pose);
        const double value = leafValue(result, context, weights);
        // BFS 已按操作步数排序。即使所有落点都必死，也保留第一个可达落点。
        if (!best.placement || value > best.value) best = {placement, value};
        if (best.value >= beta) break;
    }
    return best;
}

DealerChoice minimize(const rules::Board& board, const bag::Bag& pieces, int lines,
                      int depth, const eval::Weights& weights, Window window, SearchStats* stats);

// 中间回合的 MAX 只向上返回分值。先试单步评分高的落点，尽早提高 alpha。
double maximize(const rules::Board& board, int type, const bag::Bag& next, int lines,
                int depth, const eval::Weights& weights, Window window, SearchStats* stats) {
    const Context context{lines, next.candidates()};
    if (depth == 1) return maximizeLeaf(board, type, context, weights, window.beta, stats).value;

    struct RankedMove {
        double priority;
        rules::Board after;
        int lines;
    };
    if (stats) ++stats->bfsCalls;
    const auto placements = reach::findPlacements(board, type);
    std::vector<RankedMove> moves;
    moves.reserve(placements.size());
    for (const auto& placement : placements) {
        if (stats) ++stats->simulatedMoves;
        const auto move = eval::simulateMove(board, placement.pose);
        if (auto end = terminalValue(move, context)) {
            if (*end == kInfinity) return kInfinity;
            continue;  // 必死落点无法提高 MAX 的分值
        }
        if (stats) ++stats->orderingScores;
        moves.push_back({eval::score(move, weights), move.after, lines + move.clearedLines});
    }
    // 预估同分时保留原来的 BFS 顺序。
    std::stable_sort(moves.begin(), moves.end(), [](const RankedMove& a, const RankedMove& b) {
        return a.priority > b.priority;
    });

    double best = -kInfinity;  // 无法出生，或所有落点都必死
    for (const auto& move : moves) {
        // priority 只决定顺序，真正的分值来自下一回合。
        const auto reply = minimize(move.after, next, move.lines, depth - 1, weights, window, stats);
        best = std::max(best, reply.value);
        window.alpha = std::max(window.alpha, best);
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
        const double value = maximize(board, piece, next, lines, depth, weights, window, stats);
        if (value < worst.value) worst = {piece, value};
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
    return maximizeLeaf(board, type, context, weights, kInfinity, nullptr);
}

DealerChoice minimax(const rules::Board& board, const bag::Bag& pieces, int lines,
                     int depth, const eval::Weights& weights, SearchStats* stats) {
    if (depth < 1) throw std::invalid_argument("搜索深度至少为 1 回合");
    if (stats) *stats = {};
    return minimize(board, pieces, lines, depth, weights, {}, stats);
}

}  // namespace search
