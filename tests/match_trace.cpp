// AI 辅助编写。生成 MAX 完整对局的操作记录，交给网页原引擎回放计分。
// 用法见 match_score.mjs。编号 0 从空盘直接发牌，正数使用共同的随机首袋。
#include "../core/planner.h"
#include "../core/search.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using Clock = std::chrono::steady_clock;
using dealer::Mode;
using dealer::Evaluation;

std::string opening(int id) {
    if (!id) return {};
    std::mt19937 rng(20261227u + id);
    std::string bag = rules::kPieceChars;
    for (int i = 6; i > 0; --i) std::swap(bag[i], bag[rng() % (i+1)]);
    return bag;
}

// BFS 路径中的中途 Drop 是软降到底，最后一步垂直下落可直接硬降锁定。
std::string actions(const rules::Board& board, const rules::Pose& pose) {
    std::vector<reach::Move> path;
    if (!reach::findPath(board, pose.type, pose, path))
        throw std::logic_error("MAX returned an unreachable pose");
    std::string result;
    for (auto m : path) {
        switch (m) {
            case reach::Move::Left: result += 'L'; break;
            case reach::Move::Right: result += 'R'; break;
            case reach::Move::Down: result += 'D'; break;
            case reach::Move::Drop: result += 'S'; break;
            case reach::Move::RotateCW: result += 'C'; break;
            case reach::Move::RotateCCW: result += 'A'; break;
        }
    }
    if (!result.empty() && (result.back() == 'S' || result.back() == 'D')) result.pop_back();
    return result + 'H';
}

void play(int id, const std::string& name, Mode mode, Evaluation evaluation) {
    dealer::Planner planner;
    dealer::Request s;
    s.mode = mode;
    s.evaluation = evaluation;
    const auto prefix = opening(id);
    for (size_t i = 0; ; ++i) {
        if (s.bag.empty()) s.bag = rules::kPieceChars;
        const auto size = s.bag.size();
        dealer::Decision decision;
        long long us = -1;
        char piece;
        if (i < prefix.size()) {
            piece = prefix[i];
        } else {
            const auto t = Clock::now();
            decision = planner.decide(s);
            us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-t).count();
            piece = decision.order.at(0);
        }
        s.bag.erase(s.bag.find(piece), 1);
        auto best = search::bestPlacement(s.board, rules::pieceFromChar(piece), {s.lines, {}});
        std::string path = "-";
        bool dead = !best.placement;
        if (best.placement) {
            const auto& pose = best.placement->pose;
            path = actions(s.board, pose);
            const auto move = eval::simulateMove(s.board, pose);
            dead = move.lockOut;
            s.board = move.after;
            s.lines += move.clearedLines;
        }
        std::cout << id << ' ' << name << ' ' << size << ' ' << piece << ' ' << path
                  << ' ' << us << ' ' << decision.reused << ' ' << s.lines << ' '
                  << (dead ? "over" : s.lines >= 150 ? "won" : "playing") << ' '
                  << rules::boardToString(s.board) << ' ' << decision.gapLower << ' '
                  << decision.gapUpper << ' ' << decision.expanded << '\n';
        if (dead || s.lines >= 150) break;
    }
    std::cout.flush();
}
}  // namespace

int main(int argc, char** argv) {
    // 独立重放同一开局下实际发出的第一整袋。所有模式用相同的两种束宽复核。
    if (argc == 2 && std::string(argv[1]) == "audit") {
        std::string cells, order, error;
        int lines;
        while (std::cin >> cells >> lines >> order) {
            rules::Board board;
            if (!rules::parseBoard(cells, board, error)) throw std::runtime_error(error);
            std::cout << dealer::beamGap(board, order, lines, 12) << ' '
                      << dealer::beamGap(board, order, lines, 64) << '\n';
        }
        return 0;
    }
    const int start = argc > 1 ? std::stoi(argv[1]) : 0;
    const int end = argc > 2 ? std::stoi(argv[2]) : start;
    const std::string group = argc > 3 ? argv[3] : "live";
    if (group == "followup" && start > 0 && start <= end) {
        for (int i = start; i <= end; ++i) {
            play(i, "rollout", Mode::Rollout, Evaluation::Original);
            play(i, "rollout_max", Mode::Rollout, Evaluation::MaxMove);
            play(i, "exact", Mode::Exact, Evaluation::Original);
            play(i, "exact_max", Mode::Exact, Evaluation::MaxMove);
        }
        return 0;
    }
    if (start < 0 || end < start || (group != "live" && group != "deep" && group != "original" &&
        group != "max" && group != "board" && group != "gap")) return 1;
    for (int i = start; i <= end; ++i) {
        if (group != "gap") {
            auto evaluation = group == "max" ? Evaluation::MaxMove :
                              group == "board" ? Evaluation::MaxBoard : Evaluation::Original;
            const std::string suffix = evaluation == Evaluation::Original ? "" : "_" + group;
            play(i, "minimax" + suffix, Mode::Minimax, evaluation);
            play(i, "rollout" + suffix, Mode::Rollout, evaluation);
            play(i, "exact" + suffix, Mode::Exact, evaluation);
            play(i, "hybrid" + suffix, Mode::Hybrid, evaluation);
        }
        if (group == "gap" || group == "live" || group == "deep")
            play(i, "gap", Mode::Gap, Evaluation::Original);
        if (group == "deep") {
            play(i, "minimax2", Mode::Minimax2, Evaluation::Original);
            play(i, "minimax3", Mode::Minimax3, Evaluation::Original);
        }
    }
}
