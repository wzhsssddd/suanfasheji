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

// 直接枚举可达落点，用原始计数判断下一块能否出生。
// 不调用 take、bestPlacement 或 leafValue，独立核对 MIN 和 MAX 的组合。
void checkEnumeration(const rules::Board& board, const bag::Bag& pieces, int lines,
                      const eval::Weights& weights = {}) {
    const auto counts = pieces.counts();
    int expected = -1;
    double minimum = inf;
    for (int type = 0; type < rules::kPieceCount; ++type) {
        if (!counts[type]) continue;
        double maximum = -inf;
        for (const auto& placement : reach::findPlacements(board, type)) {
            const auto move = eval::simulateMove(board, placement.pose);
            if (move.lockOut) continue;
            if (lines + move.clearedLines >= 150) {
                maximum = inf;
                continue;
            }
            bool blocked = false;
            for (int next = 0; next < rules::kPieceCount; ++next) {
                const bool legal = pieces.k() == 0 || pieces.size() == 1 ||
                                   counts[next] > (next == type ? 1 : 0);
                if (legal && !rules::fits(move.after, rules::spawnPose(next))) blocked = true;
            }
            if (!blocked) maximum = std::max(maximum, eval::score(move, weights));
        }
        if (expected < 0 || maximum < minimum) {
            expected = type;
            minimum = maximum;
        }
    }
    const auto actual = search::worstPiece(board, pieces, lines, weights);
    assert(actual.piece == expected && actual.value == minimum);
    assert(pieces.counts() == counts);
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

}  // namespace

int main() {
    testMinimax();
    testRefill();
    testGoal();
    testTwoRounds();
    std::cout << "dealer search tests passed\n";
}
