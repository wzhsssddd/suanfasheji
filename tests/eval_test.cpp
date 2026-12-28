// 在项目根目录编译：g++ -std=c++17 -O2 tests/eval_test.cpp core/eval.cpp core/search.cpp core/reach.cpp core/rules.cpp -o eval_test.exe
#include "../core/search.h"

#include <cassert>
#include <cmath>
#include <iostream>

namespace {

using rules::Board;
constexpr double inf = std::numeric_limits<double>::infinity();

void testFeatures() {
    Board b{};
    auto f = eval::extractFeatures(b);
    assert(f.rowTransitions == 80 && f.columnTransitions == 10);
    assert(f.holes == 0 && f.holeDepth == 0 && f.rowsWithHoles == 0);
    assert(f.maxHeight == 0 && f.cumulativeWells == 0);

    // 底部三行 #.#....... / #.#....... / ..........
    b[37] = b[38] = 0b101;
    f = eval::extractFeatures(b);
    assert(f.rowTransitions == 84 && f.columnTransitions == 14);
    assert(f.holes == 2 && f.rowsWithHoles == 1 && f.holeDepth == 4);
    assert(f.maxHeight == 3 && f.cumulativeWells == 3);
    const double expected = -9.22*84 - 19.77*14 - 13.08*2 - 10.49*3 - 1.61*4 - 24.04;
    assert(std::abs(eval::boardScore(b) - expected) < 1e-9);
    
    // maxHeight 检查，暂时不用
    // eval::Weights w;
    // w.maxHeight = 0;
    // assert(std::abs(eval::boardScore(b, w) - expected - 15) < 1e-9);

    // 靠左墙的两段井，深度分别为 1 和 2。中间一行打断井深。
    b = {};
    b[36] = b[38] = b[39] = 0b10;
    f = eval::extractFeatures(b);
    assert(f.cumulativeWells == 1 + 3);
    b[0] = 1;
    assert(eval::extractFeatures(b).maxHeight == 40);
}

void testHoleDepth() {
    // 同一列从上到下为 # . # . .，三个空洞的深度分别为 1、1、0。
    Board b{};
    b[35] = b[37] = 1;
    auto f = eval::extractFeatures(b);
    assert(f.holes == 3 && f.rowsWithHoles == 3);
    assert(f.holeDepth == 2);

    // Şimşek 等 (2016) 图 1，竖直 I 块在第 5 列直落。
    // https://proceedings.mlr.press/v48/simsek16.pdf#page=3
    const std::string rows =
        "..#..#...."
        "..#####.#."
        "..########"
        "#####..##."
        ".####.###."
        ".########."
        ".##.######"
        ".#########"
        ".#########";
    std::string error;
    const bool parsed = rules::parseBoard(std::string(310, '.') + rows, b, error);
    assert(parsed);
    const auto pose = rules::hardDrop(b, {rules::I, 1, 2, 19});
    const auto move = eval::simulateMove(b, pose);
    f = eval::extractFeatures(move.after);
    assert(f.holes == 12 && f.rowsWithHoles == 6 && f.holeDepth == 12);
    assert(f.cumulativeWells == 26 && f.columnTransitions == 20);
    // 图中底部 16 行贡献 56 次，本项目还统计上方每个空行的两次墙壁转换。
    assert(f.rowTransitions == 56 + 2 * (rules::kHeight - 16));
}

void testMoves() {
    Board b{};
    // O 块只消掉下半部，剩下两格随压行落到底部。
    b[39] = 0b1111111100;
    const auto partial = eval::simulateMove(b, {rules::O, 0, 0, 38});
    assert(partial.landingHeight == 0.5 && !partial.lockOut);
    assert(partial.clearedLines == 1 && partial.erodedCells == 2);
    assert(partial.after[39] == 3 && partial.after[38] == 0);
    assert(b[39] == 0b1111111100 && b[38] == 0);
    assert(std::abs(eval::moveScore(partial) - (-12.63*0.5 + 6.60*2)) < 1e-9);

    for (int y = 36; y < 40; ++y) b[y] = rules::kFullRow ^ 1;
    const auto four = eval::simulateMove(b, {rules::I, 1, -2, 36});
    assert(four.clearedLines == 4 && four.erodedCells == 4);
    assert(four.landingHeight == 1.5 && four.after == Board{});
    const double expected = -12.63*1.5 + 6.60*16 - 9.22*80 - 19.77*10;
    assert(std::abs(eval::score(four) - expected) < 1e-9);

    b = {};
    b[20] = 1;
    const auto dead = eval::simulateMove(b, {rules::O, 0, 0, 18});
    assert(dead.lockOut && dead.after == b && eval::score(dead) == -inf);
    assert(search::leafValue(dead, {}) == -inf);
}

void testSearch() {
    Board b{};
    b[38] = b[39] = 0b1111111100;
    const auto choice = search::bestPlacement(b, rules::O);
    assert(choice.placement && choice.placement->pose.x == 0);
    const auto result = eval::simulateMove(b, choice.placement->pose);
    assert(result.clearedLines == 2 && result.after == Board{});
    assert(choice.value == eval::score(result));
    assert(search::bestPlacement(b, rules::O, {148, {}}).value == inf);

    // 第 20 行第 3 列挡住 I 的出生位置，但 O 仍能出生。
    b = {};
    b[20] = 1u << 3;
    const auto blocked = search::bestPlacement(b, rules::I);
    assert(!blocked.placement && blocked.value == -inf);
    const auto move = eval::simulateMove(b, {rules::O, 0, 0, 38});
    assert(std::isfinite(search::leafValue(move, {})));
    assert(std::isfinite(search::leafValue(move, {0, {rules::O}})));
    assert(search::leafValue(move, {0, {rules::O, rules::I}}) == -inf);

    // 消一行后遮挡格下移到第 20 行。通关优先于下一块出生检查。
    b = {};
    b[19] = 1u << 3;
    b[39] = 0b1111111100;
    const auto last = eval::simulateMove(b, {rules::O, 0, 0, 38});
    assert(search::leafValue(last, {148, {rules::I}}) == -inf);
    assert(search::leafValue(last, {149, {rules::I}}) == inf);
}

void testAllPieces() {
    Board b{};
    b[37] = 0b0000010000;
    b[38] = 0b1010011010;
    b[39] = 0b1111011111;
    for (int type = 0; type < rules::kPieceCount; ++type) {
        const auto choice = search::bestPlacement(b, type);
        assert(choice.placement);
        const auto& best = *choice.placement;
        assert(rules::fits(b, best.pose) && rules::grounded(b, best.pose));
        assert(choice.value == eval::score(eval::simulateMove(b, best.pose)));
        std::vector<reach::Move> path;
        assert(reach::findPath(b, type, best.pose, path));
        assert(static_cast<int>(path.size()) == best.steps);
        for (const auto& p : reach::findPlacements(b, type)) {
            const double value = eval::score(eval::simulateMove(b, p.pose));
            assert(value <= choice.value);
            if (value == choice.value) assert(best.steps <= p.steps);
        }
    }
}

}  // namespace

int main() {
    testFeatures();
    testHoleDepth();
    testMoves();
    testSearch();
    testAllPieces();
    std::cout << "eval and search tests passed\n";
}
