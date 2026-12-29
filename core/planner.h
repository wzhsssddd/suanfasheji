// 发块器。发牌与测试代码由 AI 辅助编写，玩家搜索直接使用项目中的 search 模块。
#pragma once

#include <string>
#include "eval.h"

namespace dealer {

enum class Mode { Minimax, Rollout, Exact, Hybrid, Gap, Minimax2, Minimax3, Random };
// 对照实验只切换发牌员的估值。玩家始终使用同一套完整 MAX 权重。
enum class Evaluation { Original, MaxMove, MaxBoard };

struct Request {
    rules::Board board{};
    std::string bag;        // 未发出的方块，每份一个字母。K=0 时七种各列一次
    int lines = 0;
    std::string committed;  // 已经发出但尚未锁定的活动块和预览块，按实际顺序
    char held = '-';
    Mode mode = Mode::Hybrid;
    Evaluation evaluation = Evaluation::Original;
    int bagK = 1;           // 0 无约束，1 标准七袋，2 十四袋
    eval::Weights exactPlayer{}; // 仅 Exact 预测玩家落点时使用，发块方的终盘排序保持不变
};

struct Decision {
    std::string order;       // 本次只发首字母；遇到终局时可能提前结束
    int maxCalls = 0;        // 实际调用 bestPlacement 的次数
    int pruned = 0;
    bool reused = false;
    bool forced = false;     // 仅指无 Hold 的可达落点模型
    int gapLower = -1, gapUpper = -1; // 新规划时的贪心损失下界与全袋上界
    int expanded = 0;
};

class Planner {
public:
    Decision decide(Request request);

private:
    // Hybrid 和 Gap 缓存上次规划的后缀。任何状态不符都重新规划。
    Mode expectedMode_ = Mode::Hybrid;
    Evaluation expectedEvaluation_ = Evaluation::Original;
    rules::Board expected_{};
    int expectedLines_ = -1;
    char expectedHold_ = '-';
    std::string suffix_;
};

// 标记旧空洞，并在锁定、消行和下移后保持原格身份。用于跨袋评价和单元测试。
rules::Board holeMask(const rules::Board& board);
rules::Board advanceHoles(const rules::Board& tags, const rules::Board& before,
                          const rules::Pose& pose, const rules::Board& after);

// 在同一序列上只改一次次优落点，再继续贪心，返回可多消的行数。
int trapGap(const rules::Board& board, const std::string& order, int lines = 0);

// 离线复核固定序列。允许使用比在线规划更宽的束，结果依旧是下界。
int beamGap(const rules::Board& board, const std::string& order, int lines, int width);

}  // namespace dealer
