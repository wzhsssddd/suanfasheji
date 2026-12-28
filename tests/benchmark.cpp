// AI 辅助编写。四种发牌策略使用同一批开局与后续随机袋，便于复现实验。
#include "../core/planner.h"
#include "../core/search.h"
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

using dealer::Mode;
using dealer::Request;
namespace {
constexpr int trials = 24;

std::string randomBag(std::mt19937& rng) {
    std::string seq = rules::kPieceChars;
    for (int i = 6; i > 0; --i) std::swap(seq[i], seq[rng() % (i + 1)]);
    return seq;
}

bool play(Request& s, char c, rules::Board* tags = nullptr) {
    auto b = search::bestPlacement(s.board, rules::pieceFromChar(c), {s.lines, {}});
    if (!b.placement) return false;
    const auto& pose = b.placement->pose;
    const auto m = eval::simulateMove(s.board, pose);
    if (m.lockOut) return false;
    if (tags) *tags = dealer::advanceHoles(*tags, s.board, pose, m.after);
    s.board = m.after;
    s.lines += m.clearedLines;
    return true;
}

struct Stats {
    int lines = 0, holes = 0, recoveredTotal = 0, survivors = 0, zero = 0;
    std::vector<double> times;

    void test(Request s, Mode mode, int index) {
        s.mode = mode;
        s.bag = rules::kPieceChars;
        int initial = s.lines;
        dealer::Planner planner;
        double elapsed = 0;
        while (!s.bag.empty()) {
            const auto begin = std::chrono::steady_clock::now();
            const char c = planner.decide(s).order.at(0);
            elapsed += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            s.bag.erase(s.bag.find(c), 1);
            if (!play(s, c)) throw std::runtime_error("unexpected top-out in low-board benchmark");
        }
        times.push_back(elapsed);
        lines += s.lines - initial;
        zero += s.lines == initial;
        holes += eval::extractFeatures(s.board).holes;
        std::mt19937 rng(220000 + index);
        for (int i = 0; i < trials; ++i) {
            Request after = s;
            auto tags = dealer::holeMask(s.board);
            for (char c : randomBag(rng))
                if (!play(after, c, &tags)) throw std::runtime_error("unexpected top-out in follow-up");
            recoveredTotal += after.lines - initial;
            for (auto row : tags)
                for (; row; row &= row - 1) ++survivors;
        }
    }
    void print(const char* name) {
        std::sort(times.begin(), times.end());
        const size_t n = times.size();
        double count = static_cast<double>(n);
        std::cout << name << " " << lines/count << " " << holes/count << " " << zero << " "
                  << recoveredTotal/(count*trials) << " " << survivors/(count*trials) << " "
                  << (times[n/2] + times[(n-1)/2])/2 << '\n';
    }
};
}  // namespace

int main(int argc, char** argv) {
    const int n = argc > 1 ? std::stoi(argv[1]) : 64;
    if (n < 1) return 1;
    std::mt19937 rng(20261227);
    randomBag(rng); // 与原实验一致，跳过单独记录的空盘样本
    Stats stats[4];
    for (int i = 1; i <= n; ++i) {
        Request s;
        for (int j = 0; j < 5; ++j)
            for (char c : randomBag(rng))
                if (!play(s, c)) return 2;
        randomBag(rng); // 留出原实验单独展示的续袋，评测统一用另一组随机数
        for (auto m : {Mode::Minimax, Mode::Rollout, Mode::Exact, Mode::Hybrid})
            stats[static_cast<int>(m)].test(s, m, i);
    }
    std::cout << "boards=" << n << " followups=" << trials << '\n'
              << "mode lines holes zero two_bag_lines surviving_holes median_ms\n"
              << std::fixed << std::setprecision(3);
    stats[0].print("minimax");
    stats[1].print("rollout");
    stats[2].print("exact");
    stats[3].print("hybrid");
}
