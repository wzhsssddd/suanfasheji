#include "eval.h"

#include <algorithm>
#include <array>
#include <limits>

namespace eval {

MoveResult simulateMove(const rules::Board& before, const rules::Pose& pose) {
    MoveResult result;
    result.after = before;
    result.lockOut = rules::lockOut(pose);
    if (result.lockOut) return result;

    int top = rules::kHeight, bottom = 0;
    for (const auto cell : rules::absoluteCells(pose)) {
        top = std::min(top, cell.y);
        bottom = std::max(bottom, cell.y);
    }
    result.landingHeight = rules::kHeight - 1 - (top + bottom) / 2.0;
    result.clearedLines = rules::lockPiece(result.after, pose, &result.erodedCells);
    return result;
}

BoardFeatures extractFeatures(const rules::Board& after) {
    BoardFeatures f;
    std::array<bool, rules::kWidth> seenBlock{};  // 上方出现过实心格就算空洞
    std::array<int, rules::kWidth> runAbove{};    // 紧贴当前格上方的连续实心格数
    std::array<int, rules::kWidth> wellDepth{};
    uint16_t previousRow = 0;  // 棋盘上方为空

    // 从顶到底扫描全部 40 行，空白行也有两次墙壁转换。
    for (int y = 0; y < rules::kHeight; ++y) {
        const uint16_t row = after[y];
        if (row && f.maxHeight == 0) f.maxHeight = rules::kHeight - y;
        bool left = true;  // 左墙
        bool hasHole = false;
        for (int x = 0; x < rules::kWidth; ++x) {
            const bool filled = (row >> x) & 1;
            const bool above = (previousRow >> x) & 1;
            const bool right = x == rules::kWidth - 1 || ((row >> (x + 1)) & 1);
            f.rowTransitions += filled != left;
            f.columnTransitions += filled != above;

            if (filled) {
                seenBlock[x] = true;
                ++runAbove[x];
            } else {
                if (seenBlock[x]) {
                    ++f.holes;
                    f.holeDepth += runAbove[x];
                    hasHole = true;
                }
                runAbove[x] = 0;
            }

            // 每个连续井段分别累加 1 + 2 + ... + d。
            if (!filled && left && right)
                f.cumulativeWells += ++wellDepth[x];
            else
                wellDepth[x] = 0;
            left = filled;
        }
        f.rowTransitions += !left;  // 右墙
        f.rowsWithHoles += hasHole;
        previousRow = row;
    }
    // 地面为实心，末行每个空格与地面之间都有一次转换。
    for (int x = 0; x < rules::kWidth; ++x)
        f.columnTransitions += !((previousRow >> x) & 1);
    return f;
}

double boardScore(const rules::Board& after, const Weights& w) {
    const auto f = extractFeatures(after);
    return w.rowTransitions * f.rowTransitions + w.columnTransitions * f.columnTransitions
         + w.holes * f.holes + w.cumulativeWells * f.cumulativeWells
         + w.holeDepth * f.holeDepth + w.rowsWithHoles * f.rowsWithHoles
         + w.maxHeight * f.maxHeight;
}

double moveScore(const MoveResult& result, const Weights& w) {
    return w.landingHeight * result.landingHeight
         + w.erodedPieceCells * result.clearedLines * result.erodedCells;
}

double score(const MoveResult& result, const Weights& w) {
    if (result.lockOut) return -std::numeric_limits<double>::infinity();
    return moveScore(result, w) + boardScore(result.after, w);
}

}  // namespace eval
