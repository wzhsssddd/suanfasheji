// AI 辅助编写。单局反事实复盘，交给 replay_probe.py 汇总。每个进程只用一组玩家权重。
#include "../core/planner.h"
#include "../core/search.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace {
constexpr int goal = 150;
enum class Mode { Audit, Train, Paired, Score };
struct State {
    rules::Board board{};
    std::string bag = rules::kPieceChars;
    int lines = 0, locks = 0;
    bool dead = false;
    bool done() const { return dead || lines >= goal; }

    void take(char piece) {
        bag.erase(bag.find(piece), 1);
        if (bag.empty()) bag = rules::kPieceChars;
    }
};

struct Frame {
    State before;
    char piece;
    rules::Pose pose;
};

struct End {
    int lines, locks;
    auto key() const { return std::make_tuple(lines >= goal, lines, locks); }
};

struct Candidate {
    rules::Pose pose;
    eval::MoveResult move;
    double value;
    State after;
    End end{};
    bool mix = false, random = false;
};

class Experiment {
    eval::Weights weights;
    Mode mode;
    dealer::Planner planner;
    // 只缓存从该状态继续正常对抗的终局。强制下一块时先执行它，再查缓存。
    using Key = std::tuple<rules::Board, std::string, int, int>;
    std::map<Key, End> cache;
    long long placed = 0, maxCalls = 0, plans = 0;

    std::string plan(const State& s) {
        dealer::Request r;
        r.mode = dealer::Mode::Exact;
        r.board = s.board;
        r.bag = s.bag;
        r.lines = s.lines;
        r.exactPlayer = weights;
        const auto d = planner.decide(r);
        maxCalls += d.maxCalls;
        ++plans;
        return d.order;
    }

    void lock(State& s, const eval::MoveResult& m) {
        if (m.lockOut) { s.dead = true; return; }
        ++placed;
        ++s.locks;
        s.lines += m.clearedLines;
        s.board = m.after;
    }

    void play(State& s, char piece, std::vector<Frame>* log = nullptr) {
        auto best = search::bestPlacement(s.board, rules::pieceFromChar(piece), {s.lines, {}}, weights);
        if (!best.placement) { s.dead = true; return; }
        auto pose = best.placement->pose;
        auto move = eval::simulateMove(s.board, pose);
        if (log && !move.lockOut) log->push_back({s, piece, pose});
        s.take(piece);
        lock(s, move);
    }

    // 已知玩家权重时，Exact 的最优序列在玩家按预测落点行动时具有最优后缀。
    // 仅在同一段连续贪心对抗中复用。每次改放或强制换块后从空计划重新搜索。
    char nextPiece(const State& s, std::string& pending) {
        if (pending.empty() || mode == Mode::Audit) pending = plan(s);
        const char piece = pending.at(0);
        pending.erase(0, 1);
        return piece;
    }

    End finish(State s) {
        std::vector<Key> path;
        std::string pending;
        End result{};
        while (!s.done()) {
            Key key{s.board, s.bag, s.lines, s.locks};
            auto it = cache.find(key);
            if (it != cache.end()) { result = it->second; break; }
            path.push_back(key);
            play(s, nextPiece(s, pending));
        }
        if (s.done()) result = {s.lines, s.locks};
        for (const auto& key : path) cache.emplace(key, result);
        return result;
    }

    // 原落点排第 0。与 bestPlacement 一样按 BFS 顺序打破同分。
    std::vector<Candidate> choices(const Frame& f, std::mt19937& rng) {
        const auto& s = f.before;
        std::vector<Candidate> v;
        for (const auto& p : reach::findPlacements(s.board, rules::pieceFromChar(f.piece))) {
            auto m = eval::simulateMove(s.board, p.pose);
            v.push_back({p.pose, m, search::leafValue(m, {s.lines, {}}, weights), s});
        }
        std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
            return a.value > b.value;
        });
        auto p = v.at(0).pose;
        if (p.r != f.pose.r || p.x != f.pose.x || p.y != f.pose.y)
            throw std::logic_error("greedy pose mismatch");

        // 随机 6 和 4+2 都不放回抽取。用同一随机排列中的相对顺序减少抽样噪声。
        std::vector<int> ids;
        for (int i = 1; i < int(v.size()); ++i) {
            ids.push_back(i);
            v[i].mix = i <= 4;
        }
        std::shuffle(ids.begin(), ids.end(), rng);
        int extra = 0;
        for (size_t i = 0; i < ids.size(); ++i) {
            auto& c = v[ids[i]];
            c.random = i < 6;
            if (!c.mix && extra < 2) { c.mix = true; ++extra; }
        }
        return v;
    }

    void review(const Frame& f, int back, unsigned seed, End original) {
        std::mt19937 rng(seed + back);
        auto v = choices(f, rng);
        if (mode != Mode::Audit) {
            v.erase(std::remove_if(v.begin()+1, v.end(), [](const Candidate& c) {
                return !c.mix;
            }), v.end());
        }
        State next = f.before;
        next.take(f.piece);
        std::cout << "S " << back << ' ' << f.before.lines << ' ' << f.piece << ' '
                  << next.bag << ' ' << rules::boardToString(f.before.board) << '\n';
        // 分别选出四种筛选策略的最佳替代点，同终局时优先原评分高、BFS 靠前的点。
        int winners[4]{};
        for (int i = 0; i < int(v.size()); ++i) {
            auto& c = v[i];
            c.after = next;
            lock(c.after, c.move);
            c.end = finish(c.after);
            if (!i && c.end.key() != original.key()) throw std::logic_error("baseline mismatch");
            const bool used[] = {true, i <= 6, c.mix, c.random};
            for (int j = 0; j < 4; ++j)
                if (used[j] && c.end.key() > v[winners[j]].end.key()) winners[j] = i;

            auto b = eval::extractFeatures(c.move.after);
            std::cout << "A " << i << ' ' << c.pose.r << ' ' << c.pose.x << ' ' << c.pose.y
                      << ' ' << c.mix << ' ' << c.random << ' ' << c.move.lockOut
                      << ' ' << c.end.lines << ' ' << c.end.locks
                      << ' ' << c.move.landingHeight << ' ' << c.move.clearedLines*c.move.erodedCells
                      << ' ' << b.rowTransitions << ' ' << b.columnTransitions << ' ' << b.holes
                      << ' ' << b.cumulativeWells << ' ' << b.holeDepth << ' ' << b.rowsWithHoles << '\n';
        }

        if (mode == Mode::Train) return;
        if (mode == Mode::Paired) {
            // 差值法的复验排除两边自然选中的首块，防止筛选用过的续路再充当验证。
            const int best = winners[0];
            if (!best || v[best].after.done()) return;
            const char a = plan(v[0].after).at(0), b = plan(v[best].after).at(0);
            std::cout << "N " << best << ' ' << a << ' ' << b << '\n';
            next.bag.erase(std::remove_if(next.bag.begin(), next.bag.end(),
                           [&](char c) { return c == a || c == b; }), next.bag.end());
            std::fill(winners, winners+4, best);
        }
        // 对每个胜出点强制相同的合法下一块，之后恢复 Exact。多个策略选中同一点只算一次。
        for (char piece : next.bag) {
            for (int i = 0; i < int(v.size()); ++i) {
                if (i && std::find(winners, winners+4, i) == winners+4) continue;
                auto branch = v[i].after;
                if (!branch.done()) play(branch, piece);
                auto end = finish(branch);
                std::cout << "P " << i << ' ' << piece << ' ' << end.lines << ' ' << end.locks << '\n';
            }
        }
        std::cout.flush();
    }

public:
    Experiment(eval::Weights w, Mode m) : weights(w), mode(m) {}

    void run(unsigned id, unsigned seed, const std::string& opening) {
        auto sorted = opening;
        std::sort(sorted.begin(), sorted.end());
        if (sorted != rules::kPieceChars) throw std::invalid_argument("invalid opening");
        State s;
        for (char c : opening) play(s, c);
        std::vector<Frame> log;
        std::string pending;
        while (!s.done()) play(s, nextPiece(s, pending), &log);
        std::cout << "G " << id << ' ' << opening << ' ' << s.lines << ' ' << s.locks << '\n';
        if (s.dead && mode != Mode::Score) {
            const int window = mode == Mode::Audit ? 21 : 14;
            for (int back = 1; back <= std::min(window, int(log.size())); ++back)
                review(log[log.size()-back], back, seed + id * 31u, {s.lines, s.locks});
        }
        std::cout << "C " << placed << ' ' << plans << ' ' << maxCalls << '\n';
    }
};
} // namespace

int main(int argc, char** argv) try {
    Mode mode = Mode::Audit;
    if (argc > 1) {
        const std::string option = argv[1];
        if (option == "--train") mode = Mode::Train;
        if (option == "--paired") mode = Mode::Paired;
        if (option == "--score") mode = Mode::Score;
        if (mode != Mode::Audit) { ++argv; --argc; }
    }
    if (argc != 3 && argc != 11)
        throw std::invalid_argument("usage: replay_probe (id | --train/--paired/--score opening) seed [8 player weights]");
    eval::Weights w;
    if (argc == 11) {
        double* fields[] = {&w.landingHeight, &w.erodedPieceCells, &w.rowTransitions, &w.columnTransitions,
                            &w.holes, &w.cumulativeWells, &w.holeDepth, &w.rowsWithHoles};
        for (int i = 0; i < 8; ++i) {
            *fields[i] = std::stod(argv[i+3]);
            if (!std::isfinite(*fields[i])) throw std::invalid_argument("invalid weight");
        }
    }
    unsigned id = 0;
    std::string opening = argv[1];
    if (mode == Mode::Audit) {
        // 保留与 match_trace.cpp 一致的编号及随机首袋。
        id = std::stoul(argv[1]);
        std::mt19937 rng(20261227u + id);
        opening = rules::kPieceChars;
        for (int i = 6; i > 0; --i) std::swap(opening[i], opening[rng() % (i+1)]);
    }
    Experiment(w, mode).run(id, std::stoul(argv[2]), opening);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
