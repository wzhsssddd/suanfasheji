// AI 辅助编写。测试实际调用项目的 BFS、MAX、消行和发牌代码。
#include "../core/planner.h"
#include "../core/search.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <tuple>

using dealer::Mode;
using dealer::Planner;
using dealer::Request;
using rules::Board;

namespace {
Request example() {
    Request r;
    r.lines = 12;
    r.bag = "IJLOSTZ";
    std::string err;
    const std::string bottom = "#........#" "#........#" "#.......##" "#.#...#.##" "###..#####";
    assert(rules::parseBoard(std::string(350, '.') + bottom, r.board, err));
    return r;
}

double put(Request& r, char c, const eval::Weights& weights = {}) {
    const auto choice = search::bestPlacement(r.board, rules::pieceFromChar(c), {r.lines, {}}, weights);
    assert(choice.placement);
    const auto m = eval::simulateMove(r.board, choice.placement->pose);
    assert(!m.lockOut);
    r.lines += m.clearedLines;
    r.board = m.after;
    return choice.value;
}

void testTrap() {
    for (auto mode : {Mode::Minimax, Mode::Rollout, Mode::Exact, Mode::Hybrid}) {
        auto r = example();
        r.mode = mode;
        Planner planner;
        const auto start = std::chrono::steady_clock::now();
        std::string order;
        int calls = 0, cuts = 0;
        while (!r.bag.empty()) {
            const auto decision = planner.decide(r);
            if (mode == Mode::Hybrid && !order.empty() && r.bag.size() > 1)
                assert(decision.reused && decision.maxCalls == 1);
            if (order.empty() && mode == Mode::Exact)
                assert(decision.order == "TZOLJIS");
            calls += decision.maxCalls;
            cuts += decision.pruned;
            const auto c = decision.order.front();
            assert(r.bag.find(c) != std::string::npos);
            order += c;
            r.bag.erase(r.bag.find(c), 1);
            put(r, c);
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        const char* names[] = {"minimax", "rollout", "exact", "hybrid"};
        std::cout << names[static_cast<int>(mode)] << " " << order
                  << " cleared=" << r.lines - 12 << " holes=" << eval::extractFeatures(r.board).holes
                  << " maxCalls=" << calls << " pruned=" << cuts << " ms=" << ms << '\n';
        if (mode == Mode::Minimax) assert(order == "ZIOJLST" && r.lines == 14);
        if (mode == Mode::Exact) assert(order == "TZOLJIS" && r.lines == 12 && cuts > 0);
    }
    assert(dealer::trapGap(example().board, "TZOLJIS", 12) == 4);
}

// 以独立的小袋全排列核对 DFS 和剪枝结果。
void testExact() {
    for (const char* bag : {"IO", "STZ", "IJOS", "JLSTZ"}) {
        Request r = example();
        r.bag = bag;
        r.mode = Mode::Exact;
        auto seq = r.bag;
        std::tuple<int, int, double, std::string> best{999, 0, 0, ""};
        std::pair<double, std::string> moveBest{1e9, ""}, boardBest{1e9, ""};
        do {
            auto end = r;
            double value = 0;
            for (char c : seq) value = put(end, c);
            moveBest = std::min(moveBest, std::make_pair(value, seq));
            boardBest = std::min(boardBest, std::make_pair(eval::boardScore(end.board), seq));
            best = std::min(best, std::make_tuple(end.lines, -eval::extractFeatures(end.board).holes,
                                                  eval::boardScore(end.board), seq));
        } while (std::next_permutation(seq.begin(), seq.end()));
        std::reverse(r.bag.begin(), r.bag.end());
        assert(Planner{}.decide(r).order == std::get<3>(best));
        r.evaluation = dealer::Evaluation::MaxMove;
        assert(Planner{}.decide(r).order == moveBest.second);
        r.evaluation = dealer::Evaluation::MaxBoard;
        assert(Planner{}.decide(r).order == boardBest.second);
    }
}

// Exact 可以知道玩家的权重，但对终盘的排序仍用原始标准。
void testExactPlayer() {
    auto r = example();
    r.mode = Mode::Exact;
    r.bag = "IJLOS";
    const auto original = Planner{}.decide(r).order;
    r.exactPlayer.landingHeight = -2;
    r.exactPlayer.holes = -150;
    r.exactPlayer.erodedPieceCells = 0;
    auto seq = r.bag;
    std::tuple<int, int, double, std::string> best{999, 0, 0, ""};
    do {
        auto end = r;
        for (char c : seq) put(end, c, r.exactPlayer);
        best = std::min(best, std::make_tuple(end.lines, -eval::extractFeatures(end.board).holes,
                                              eval::boardScore(end.board), seq));
    } while (std::next_permutation(seq.begin(), seq.end()));
    assert(Planner{}.decide(r).order == std::get<3>(best));
    assert(original != std::get<3>(best));
}

// 在小袋上独立全枚举所有可达摆法，核对可行下界和跨所有排列的上界。
int oracle(const Board& board, const std::string& order, int lines) {
    int best = lines;
    if (order.empty() || lines >= 150) return best;
    for (const auto& p : reach::findPlacements(board, rules::pieceFromChar(order[0]))) {
        const auto m = eval::simulateMove(board, p.pose);
        if (!m.lockOut)
            best = std::max(best, oracle(m.after, order.substr(1), lines + m.clearedLines));
    }
    return best;
}

void testGap() {
    auto r = example();
    r.mode = Mode::Gap;
    Planner planner;
    const auto plan = planner.decide(r);
    std::cout << "gap " << plan.order << " lower=" << plan.gapLower
              << " upper=" << plan.gapUpper << " expanded=" << plan.expanded << '\n';
    assert(plan.order == "TZOLJIS" && plan.gapLower == 4 && plan.gapUpper == 4);
    put(r, plan.order.front());
    r.bag.erase(r.bag.find(plan.order.front()), 1);
    const auto cached = planner.decide(r);
    assert(cached.reused && cached.order == plan.order.substr(1));
    r.mode = Mode::Hybrid;
    put(r, cached.order.front());
    r.bag.erase(r.bag.find(cached.order.front()), 1);
    assert(!planner.decide(r).reused);
    r.evaluation = dealer::Evaluation::MaxMove;
    auto first = planner.decide(r).order.front();
    put(r, first);
    r.bag.erase(r.bag.find(first), 1);
    r.evaluation = dealer::Evaluation::Original;
    assert(!planner.decide(r).reused);

    r = example();
    r.mode = Mode::Gap;
    for (char c : std::string("TZOL")) put(r, c);
    r.bag = "IJS";
    const auto small = Planner{}.decide(r);
    auto seq = r.bag;
    int optimum = 0, chosen = -1;
    do {
        auto end = r;
        for (char c : seq) put(end, c);
        const int diff = oracle(r.board, seq, r.lines) - end.lines;
        optimum = std::max(optimum, diff);
        if (seq == small.order) chosen = diff;
    } while (std::next_permutation(seq.begin(), seq.end()));
    assert(small.gapLower <= chosen && optimum <= small.gapUpper);
    assert(chosen == 2 && optimum == 2 && small.order == "JIS");
    r.board = {};
    r.bag = "OI";
    const auto zero = Planner{}.decide(r);
    assert(zero.order.size() == 2 && zero.gapLower == 0 && zero.gapUpper == 0);
    r.board[19] = 1u << 4;
    r.board[20] = 1u << 4;
    const auto dead = Planner{}.decide(r);
    assert(dead.order.size() == 2 && dead.gapLower == 0);
}

void testReplan() {
    for (int change = 0; change < 4; ++change) {
        Planner planner;
        auto r = example();
        r.bag = "IJOS";
        const auto plan = planner.decide(r).order;
        r.bag.erase(r.bag.find(plan.front()), 1);
        if (change == 0) r.committed = plan.substr(0, 1);
        // change == 1 保留原盘面，模拟暂存导致的预测偏差。
        if (change == 2) { put(r, plan.front()); r.held = 'T'; }
        if (change == 3) { put(r, plan.front()); ++r.lines; }
        const auto out = planner.decide(r);
        assert(out.reused == (change == 0));
        if (change == 0) assert(out.order == plan.substr(1));
        else assert(out.order == Planner{}.decide(r).order);
    }
    auto r = example();
    r.bag = "IJOS";
    r.mode = Mode::Exact;
    r.committed = "TZL";
    auto simulated = r;
    for (char c : r.committed) put(simulated, c);
    simulated.committed.clear();
    assert(Planner{}.decide(r).order == Planner{}.decide(simulated).order);
}

void testHoles() {
    // 底行消除使原洞从第 38 行移到第 39 行。
    Board b{};
    b[37] = 1;
    b[39] = rules::kFullRow ^ (15u << 3);
    auto p = rules::hardDrop(b, rules::spawnPose(rules::I));
    auto m = eval::simulateMove(b, p);
    assert(m.clearedLines == 1);
    auto tracked = dealer::advanceHoles(dealer::holeMask(b), b, p, m.after);
    assert(tracked[38] == 0 && tracked[39] == 1);
    b = {};
    b[38] = rules::kFullRow ^ (15u << 3);
    b[39] = 1u << 3;
    p = rules::hardDrop(b, rules::spawnPose(rules::I));
    m = eval::simulateMove(b, p);
    assert(m.clearedLines == 1 && dealer::holeMask(b)[39] != 0);
    assert(dealer::advanceHoles(dealer::holeMask(b), b, p, m.after) == Board{});
}

void testMultiRound() {
    // 预测活动块和预览后，Planner 必须与直接搜索同一盘面、同一袋子的结果一致。
    Planner planner;
    for (const auto mode : {Mode::Minimax2, Mode::Minimax3}) {
        Request r = example();
        r.mode = mode;
        r.committed = "TJ";
        auto predicted = r;
        for (char c : r.committed) put(predicted, c);
        for (const auto k : {1, 2, 10}) {
            r.bagK = k;
            r.bag = k == 1 ? "OI" : "OII";
            bag::Bag pieces(k);
            const bool valid = pieces.restore({k == 1 ? 1 : 2, 0, 0, 1, 0, 0, 0});
            assert(valid);
            const int depth = mode == Mode::Minimax2 ? 2 : 3;
            const auto direct = search::minimax(predicted.board, pieces, predicted.lines, depth);
            const auto out = planner.decide(r);
            assert(!out.reused && out.order == std::string(1, rules::kPieceChars[direct.piece]));
        }
    }
    Request r;
    r.bagK = 0;
    r.bag = rules::kPieceChars;
    r.mode = Mode::Minimax2;
    const auto direct = search::minimax(r.board, bag::Bag(0), 0, 2);
    assert(planner.decide(r).order.front() == rules::kPieceChars[direct.piece]);
    r.mode = Mode::Random;
    r.bagK = 2;
    r.bag = "OO";
    assert(planner.decide(r).order == "O");
    r.bag = "IO";
    for (auto mode : {Mode::Exact, Mode::Rollout, Mode::Hybrid, Mode::Gap}) {
        r.mode = mode;
        bool rejected = false;
        try { planner.decide(r); } catch (const std::invalid_argument&) { rejected = true; }
        assert(rejected);
    }
}

void testTerminal() {
    Request r;
    r.bag = "OI";
    r.board[19] = 1u << 4; // 挡住 O 出生，I 在第 20 行出生
    const auto out = Planner{}.decide(r);
    assert(out.order == "O" && out.forced);
    r.board = {};
    r.board[39] = rules::kFullRow ^ (15u << 3);
    r.lines = 149;
    r.bag = "IT";
    r.mode = Mode::Exact;
    const auto win = search::bestPlacement(r.board, rules::I, {149, {}});
    assert(win.value == std::numeric_limits<double>::infinity());
    assert(Planner{}.decide(r).order.front() == 'T');
    for (std::string bad : {"", "II", "?"}) {
        r.bag = bad;
        bool failed = false;
        try { Planner{}.decide(r); } catch (const std::invalid_argument&) { failed = true; }
        assert(failed);
    }
}
}  // namespace

int main() {
    testTrap();
    testExact();
    testExactPlayer();
    testGap();
    testReplan();
    testHoles();
    testMultiRound();
    testTerminal();
    std::cout << "planner tests passed\n";
}
