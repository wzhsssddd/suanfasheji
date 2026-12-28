#include "../core/search.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

constexpr double inf = std::numeric_limits<double>::infinity();

bag::Bag makeBag(int k, const bag::Counts& counts) {
    bag::Bag pieces(k);
    const bool valid = pieces.restore(counts);
    assert(valid);
    return pieces;
}

// 不剪枝的对照搜索。独立更新袋子和判定终局，不调用生产代码的 MIN、MAX。
search::DealerChoice enumerate(const rules::Board& board, int k, const bag::Counts& counts,
                               int lines, int depth, const eval::Weights& weights,
                               search::SearchStats& stats) {
    int expected = -1;
    double minimum = inf;
    for (int type = 0; type < rules::kPieceCount; ++type) {
        if (!counts[type]) continue;
        auto remaining = counts;
        if (k > 0) {
            --remaining[type];
            if (remaining == bag::Counts{}) remaining.fill(k);
        }
        double maximum = -inf;
        ++stats.bfsCalls;
        for (const auto& placement : reach::findPlacements(board, type)) {
            ++stats.simulatedMoves;
            const auto move = eval::simulateMove(board, placement.pose);
            if (move.lockOut) continue;
            if (lines + move.clearedLines >= 150) {
                maximum = inf;
                continue;
            }
            bool blocked = false;
            for (int next = 0; next < rules::kPieceCount; ++next) {
                if (remaining[next] && !rules::fits(move.after, rules::spawnPose(next))) blocked = true;
            }
            if (blocked) continue;
            const double value = depth == 1 ? eval::score(move, weights)
                : enumerate(move.after, k, remaining, lines + move.clearedLines,
                            depth - 1, weights, stats).value;
            maximum = std::max(maximum, value);
        }
        if (expected < 0 || maximum < minimum) {
            expected = type;
            minimum = maximum;
        }
    }
    return {static_cast<rules::Piece>(expected), minimum};
}

void checkEnumeration(const rules::Board& board, const bag::Bag& pieces, int lines,
                      int depth = 1, const eval::Weights& weights = {}) {
    const auto counts = pieces.counts();
    search::SearchStats full, pruned;
    const auto expected = enumerate(board, pieces.k(), counts, lines, depth, weights, full);
    const auto actual = search::minimax(board, pieces, lines, depth, weights, &pruned);
    assert(actual.piece == expected.piece && actual.value == expected.value);
    assert(pruned.bfsCalls <= full.bfsCalls && pruned.simulatedMoves <= full.simulatedMoves);
    assert(pieces.counts() == counts);
}

void testAlphaBeta() {
    // 空盘两回合没有通关或必死分支。这里减少的工作量来自 Alpha-Beta。
    const rules::Board empty{};
    const bag::Bag bag7(1);
    search::SearchStats full, pruned;
    const auto expected = enumerate(empty, 1, bag7.counts(), 0, 2, {}, full);
    const auto actual = search::minimax(empty, bag7, 0, 2, {}, &pruned);
    assert(actual.piece == expected.piece && actual.value == expected.value);
    assert(pruned.bfsCalls > 0 && pruned.bfsCalls < full.bfsCalls);
    assert(pruned.simulatedMoves > 0 && pruned.simulatedMoves < full.simulatedMoves);
    std::cout << "empty 7-bag, depth 2: BFS " << full.bfsCalls << " -> " << pruned.bfsCalls
              << ", moves " << full.simulatedMoves << " -> " << pruned.simulatedMoves << '\n';

    // 所有落点同分，等号触发剪枝仍应保留第一个合法形状。
    const eval::Weights zero{0, 0, 0, 0, 0, 0, 0, 0, 0};
    const auto partial = makeBag(2, {0, 1, 0, 2, 0, 1, 0});
    checkEnumeration(empty, partial, 0, 2, zero);
    rules::Board board{};
    board[37] = 0b0000010000;
    board[38] = 0b1010011010;
    board[39] = 0b1111011111;
    checkEnumeration(board, bag::Bag(0), 23, 2);
    checkEnumeration(board, partial, 149, 2);
    checkEnumeration(board, makeBag(1, {0, 0, 0, 1, 0, 0, 0}), 10, 2);
    checkEnumeration(board, makeBag(2, {1, 0, 0, 2, 0, 0, 0}), 23, 3);
    board[20] = 1u << 3;
    checkEnumeration(board, bag7, 0, 2);
}

void testMinimax() {
    rules::Board board{};
    for (int k : {0, 1, 2, bag::kMaxK}) checkEnumeration(board, bag::Bag(k), 0);
    board[37] = 0b0000010000;
    board[38] = 0b1010011010;
    board[39] = 0b1111011111;
    const auto partial = makeBag(2, {0, 1, 0, 2, 0, 2, 0});
    checkEnumeration(board, partial, 23);
    checkEnumeration(board, partial, 149);
    const eval::Weights zero{0, 0, 0, 0, 0, 0, 0, 0, 0};
    const auto tie = search::worstPiece(board, partial, 0, zero);
    assert(tie.piece == rules::J && tie.value == 0);
}

void testRefill() {
    rules::Board board{};
    board[20] = 1u << 3;  // I 无法出生，O 仍能下落
    const auto onlyI = makeBag(1, {1, 0, 0, 0, 0, 0, 0});
    assert(search::worstPiece(board, onlyI, 0).value == -inf);

    // 取走第一个 O 后只剩 O，取走最后一个 O 后新袋可以发 I。
    const auto two = makeBag(2, {0, 0, 0, 2, 0, 0, 0});
    const auto last = makeBag(2, {0, 0, 0, 1, 0, 0, 0});
    assert(std::isfinite(search::worstPiece(board, two, 0).value));
    const auto loss = search::worstPiece(board, last, 0);
    assert(loss.piece == rules::O && loss.value == -inf);
    checkEnumeration(board, two, 0);
    checkEnumeration(board, last, 0);
}

void testGoal() {
    rules::Board board{};
    board[39] = rules::kFullRow ^ 1;  // 只缺最左格，J、L 能补齐，O 不能
    const auto jl = makeBag(1, {0, 1, 1, 0, 0, 0, 0});
    const auto win = search::worstPiece(board, jl, 149);
    assert(win.piece == rules::J && win.value == inf);
    const auto jlo = makeBag(1, {0, 1, 1, 1, 0, 0, 0});
    const auto avoid = search::worstPiece(board, jlo, 149);
    assert(avoid.piece == rules::O && std::isfinite(avoid.value));
    checkEnumeration(board, jlo, 149);
}

void testTwoRounds() {
    // 袋里只剩 I、O，第一块选定后第二块唯一，第二块落地后补满七袋。
    const rules::Board empty{};
    const auto io = makeBag(1, {1, 0, 0, 1, 0, 0, 0});
    const auto full = bag::Bag(1).candidates();
    auto playInOrder = [&](rules::Piece first, rules::Piece second) {
        double best = -inf;
        for (const auto& p : reach::findPlacements(empty, first)) {
            const auto move = eval::simulateMove(empty, p.pose);
            const auto reply = search::bestPlacement(move.after, second, {0, full});
            best = std::max(best, reply.value);
        }
        return best;
    };
    const double iFirst = playInOrder(rules::I, rules::O);
    const double oFirst = playInOrder(rules::O, rules::I);
    const auto one = search::minimax(empty, io, 0, 1);
    const auto two = search::minimax(empty, io, 0, 2);
    assert(one.piece == rules::O);
    assert(iFirst < oFirst && two.piece == rules::I && two.value == iFirst);
    assert(io.size() == 2);

    // 每次落 O 最多消一行。第一步消行数必须传给第二步，才会在第二步通关。
    rules::Board board{};
    board[39] = 0b1111111100;
    board[38] = 0b1111110000;
    const auto oo = makeBag(2, {0, 0, 0, 2, 0, 0, 0});
    assert(std::isfinite(search::minimax(board, oo, 148, 1).value));
    assert(search::minimax(board, oo, 148, 2).value == inf);
    assert(search::minimax(board, oo, 149, 2).value == inf);

    // 只剩一个 O 时，第二回合需要在新袋的七种块中选最坏的。
    const auto last = makeBag(1, {0, 0, 0, 1, 0, 0, 0});
    double expected = -inf;
    for (const auto& p : reach::findPlacements(empty, rules::O)) {
        const auto move = eval::simulateMove(empty, p.pose);
        expected = std::max(expected, search::worstPiece(move.after, bag::Bag(1), 0).value);
    }
    assert(search::minimax(empty, last, 0, 2).value == expected);
    board[20] = 1u << 3;
    assert(search::minimax(board, io, 0, 2).value == -inf);
    try {
        search::minimax(empty, io, 0, 0);
        assert(false);
    } catch (const std::invalid_argument&) {}
}

void testMaxOrdering() {
    // 底行左侧缺两格，袋中只剩 I 和 O。只按最后一步的落点高度打分。
    rules::Board board{};
    board[39] = 0b1111111100;
    const auto io = makeBag(1, {1, 0, 0, 1, 0, 0, 0});
    const eval::Weights low{-1, 0, 0, 0, 0, 0, 0, 0, 0};
    const auto iMoves = reach::findPlacements(board, rules::I);
    const auto oMoves = reach::findPlacements(board, rules::O);
    assert(oMoves.front().pose.x != 0);
    search::SearchStats stats;
    const auto choice = search::minimax(board, io, 0, 2, low, &stats);
    // 先发 I 时，第二步 O 最低高度为 0.5，故 beta 为 -0.5。
    // 先发 O 时，排序把最左侧的消行落点提前，第二步 I 就能平放到底，立即剪枝。
    assert(choice.piece == rules::I && choice.value == -0.5);
    assert(stats.orderingScores == iMoves.size() + oMoves.size());
    assert(stats.bfsCalls == 2 + iMoves.size() + 1);
    checkEnumeration(board, io, 0, 2, low);

    // 单回合无需预排序。同分时玩家仍选 BFS 第一个落点。
    const eval::Weights zero{0, 0, 0, 0, 0, 0, 0, 0, 0};
    const auto tie = search::minimax(board, io, 0, 1, zero, &stats);
    assert(tie.piece == rules::I && stats.orderingScores == 0);
    const auto player = search::bestPlacement(board, rules::O, {}, zero);
    assert(player.placement && player.placement->pose.x == oMoves.front().pose.x);
}

void testThirdRoundTerminals() {
    const auto ooo = makeBag(3, {0, 0, 0, 3, 0, 0, 0});
    rules::Board board{};
    board[39] = 0b1111000000;  // 恰好需要三个 O 才能消完最后一行
    assert(std::isfinite(search::minimax(board, ooo, 149, 2).value));
    assert(search::minimax(board, ooo, 149, 3).value == inf);
    checkEnumeration(board, ooo, 149, 3);

    board = {};
    board[20] = 1u << 3;  // 直到第三个 O 取走后补袋，才能发无法出生的 I
    assert(std::isfinite(search::minimax(board, ooo, 0, 2).value));
    assert(search::minimax(board, ooo, 0, 3).value == -inf);
    checkEnumeration(board, ooo, 0, 3);
}

}  // namespace

int main() {
    testMinimax();
    testRefill();
    testGoal();
    testTwoRounds();
    testAlphaBeta();
    testMaxOrdering();
    testThirdRoundTerminals();
    std::cout << "dealer search tests passed\n";
}
