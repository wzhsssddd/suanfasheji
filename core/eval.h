// 单次落块的评价。前八项为 BCTS 权重，最大高度为本项目新增特征。
#pragma once

#include "rules.h"

namespace eval {

struct Weights {
    double landingHeight = -12.63;
    double erodedPieceCells = 6.60;
    double rowTransitions = -9.22;
    double columnTransitions = -19.77;
    double holes = -13.08;
    double cumulativeWells = -10.49;
    double holeDepth = -1.61;
    double rowsWithHoles = -24.04;
    double maxHeight = 0.0;  // 暂时用不到，多层搜索以后再用
};

struct BoardFeatures {
    int rowTransitions = 0;
    int columnTransitions = 0;
    int holes = 0;
    int cumulativeWells = 0;
    int holeDepth = 0;
    int rowsWithHoles = 0;
    int maxHeight = 0;
};

struct MoveResult {
    rules::Board after{};
    double landingHeight = 0;  // 消行前，最低格和最高格的平均高度，底行高度为 0
    int clearedLines = 0;
    int erodedCells = 0;       // 本次方块被消掉的格子数
    bool lockOut = false;      // 全部锁在隐藏区，after 保持原盘面
};

// pose 应为 BFS 返回的合法落点。模拟过程不修改 before。
MoveResult simulateMove(const rules::Board& before, const rules::Pose& pose);
BoardFeatures extractFeatures(const rules::Board& after);
double boardScore(const rules::Board& after, const Weights& w = {});
double moveScore(const MoveResult& result, const Weights& w = {});
// 单步选择或搜索叶子使用。锁定出界返回负无穷。
double score(const MoveResult& result, const Weights& w = {});

}  // namespace eval
