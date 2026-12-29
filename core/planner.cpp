// 发块规划。玩家 MAX 来自 ka1shu1/eval。发牌、复评及缓存由 AI 辅助编写。
#include "planner.h"
#include "bag.h"
#include "search.h"

#include <algorithm>
#include <limits>
#include <map>
#include <random>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace dealer {
using rules::Board;

Board holeMask(const Board& board) {
    Board tags{};
    uint16_t seen = 0;
    for (int y = 0; y < rules::kHeight; ++y) {
        seen |= board[y];
        tags[y] = seen & ~board[y];
    }
    return tags;
}

Board advanceHoles(const Board& tags, const Board& before,
                   const rules::Pose& pose, const Board& after) {
    Board filled = before, kept{};
    for (auto c : rules::absoluteCells(pose)) filled[c.y] |= 1u << c.x;
    const Board hidden = holeMask(after);
    int dst = rules::kHeight - 1;
    for (int y = dst; y >= 0; --y) {
        if (filled[y] == rules::kFullRow) continue;
        // 已被填上、所在行消失或失去覆盖的洞均不再计入，不能用新洞替代。
        kept[dst] = tags[y] & ~filled[y] & hidden[dst];
        --dst;
    }
    return kept;
}

namespace {
constexpr int kGoal = 150;
constexpr int kTop = 16;
constexpr int kSamples = 8;
constexpr int kDanger = 15;
constexpr int kOrdersPerFirst = 3;
constexpr int kBeam = 12;

struct State {
    Board board;
    int lines;
    bool dead = false;
    double lastValue = -std::numeric_limits<double>::infinity();
    bool finished() const { return dead || lines >= kGoal; }
};

struct Step {
    State next;
    rules::Pose pose{};
};

using Key = std::tuple<int, int, int, double, std::string>;

double estimate(const State& s, Evaluation evaluation) {
    if (evaluation == Evaluation::MaxBoard && !s.finished()) return eval::boardScore(s.board);
    return s.lastValue;
}

Key rank(const State& s, const std::string& order, Evaluation evaluation) {
    if (s.dead) return {-1, static_cast<int>(order.size()), s.lines, 0, order};
    if (evaluation != Evaluation::Original && !s.finished())
        return {0, 0, 0, estimate(s, evaluation), order};
    const auto f = eval::extractFeatures(s.board);
    return {s.lines >= kGoal ? 1 : 0, s.lines, -f.holes, eval::boardScore(s.board), order};
}

std::string without(std::string bag, char c) {
    bag.erase(bag.find(c), 1);
    return bag;
}

void validate(const std::string& pieces) {
    for (char c : pieces)
        if (rules::pieceFromChar(c) < 0) throw std::invalid_argument("invalid piece");
}

// 即使把每块拆成四个任意放置的小格，想消 k 行也至少要补完最便宜的 k 行。
// 消行只会平移其余行，不会合并两行。达到 150 行的最后一步最多多消 3 行。
int lineCeiling(const State& s, int remaining) {
    if (s.finished() || !remaining) return s.lines;
    std::array<int, rules::kWidth + 1> rows{};
    for (auto bits : s.board) {
        int cost = rules::kWidth;
        for (; bits; bits &= bits - 1) --cost;
        ++rows[cost];
    }
    // 正常的锁定后局面没有满行。手工传入的测试盘面也要算上已有满行。
    int cells = 4 * remaining, possible = s.lines + rows[0];
    for (int cost = 1; cost <= rules::kWidth && cost <= cells; ++cost) {
        const int count = std::min(rows[cost], cells / cost);
        possible += count;
        cells -= count * cost;
    }
    return std::min({possible, s.lines + 4 * remaining + rows[0], kGoal + 3 + rows[0]});
}

// 一次发牌请求内共享 (盘面、累计消行、块) 的 MAX 结果，避免跨局污染。
class Search {
public:
    explicit Search(Evaluation evaluation = Evaluation::Original, eval::Weights player = {})
        : evaluation(evaluation), player(player) {}
    Decision result;

    Step play(const State& s, char c) {
        auto [it, fresh] = memo.try_emplace({s.board, s.lines, c});
        if (fresh) {
            ++result.maxCalls;
            const auto best = search::bestPlacement(s.board, rules::pieceFromChar(c), {s.lines, {}}, player);
            if (!best.placement) {
                it->second.next = {s.board, s.lines, true};
            } else {
                const auto pose = best.placement->pose;
                const auto m = eval::simulateMove(s.board, pose);
                it->second = {{m.after, s.lines + m.clearedLines, m.lockOut, best.value}, pose};
            }
        }
        return it->second;
    }

    State follow(State s, const std::string& order) {
        for (char c : order) {
            if (s.finished()) break;
            s = play(s, c).next;
        }
        return s;
    }

    char minimax(const State& s, const std::string& bag) {
        char choice = bag.front();
        double worst = std::numeric_limits<double>::infinity();
        for (char c : bag) {
            const double v = estimate(play(s, c).next, evaluation);
            if (v < worst) {
                worst = v;
                choice = c;
            }
        }
        return choice;
    }

    // 每个首块都用逐块 Min-Max 补全剩余袋。发出首块后，下次请求再评估。
    std::string rollout(const State& s, const std::string& bag) {
        Key best;
        std::string chosen;
        for (char c : bag) {
            State end = play(s, c).next;
            std::string left = without(bag, c), order(1, c);
            while (!left.empty() && !end.finished()) {
                char p = minimax(end, left);
                end = play(end, p).next;
                left = without(left, p);
                order += p;
            }
            Key key = rank(end, order, evaluation);
            if (chosen.empty() || key < best) {
                best = key;
                chosen = order;
            }
        }
        return chosen;
    }

    int gap(const State& root, const std::string& order) {
        const State base = follow(root, order);
        if (base.finished()) return 0;
        int best = base.lines;
        State s = root;
        for (size_t i = 0; i < order.size(); ++i) {
            const char c = order[i];
            const int type = rules::pieceFromChar(c);
            const auto greedy = play(s, c);
            double second = -std::numeric_limits<double>::infinity();
            State alt = s;
            for (const auto& p : reach::findPlacements(s.board, type)) {
                const auto m = eval::simulateMove(s.board, p.pose);
                const double v = search::leafValue(m, {s.lines, {}});
                // 选严格低于最优的最高分，平分保留 BFS 顺序。
                if (v < greedy.next.lastValue && v > second) {
                    second = v;
                    alt = {m.after, s.lines + m.clearedLines};
                }
            }
            if (second > -std::numeric_limits<double>::infinity()) {
                const State end = follow(alt, order.substr(i + 1));
                if (!end.dead) best = std::max(best, end.lines);
            }
            s = greedy.next;
        }
        return best - base.lines;
    }

    // Gap v1。按首块分组，防止全部候选挤在同一前缀。不按贪心终盘去重，
    // 因为即便 MAX 得到相同盘面，提前看见这两条序列的人也可能消掉不同的行数。
    using Candidate = std::tuple<int, int, double, std::string>;
    void shortlist(const State& s, const std::string& left, const std::string& prefix,
                   std::vector<Candidate>& group) {
        if (group.size() == kOrdersPerFirst && s.lines > std::get<0>(group.back())) {
            ++result.pruned;
            return;
        }
        if (left.empty() || s.finished()) {
            // MAX 出局时固定一个字典序补全，另一条路线仍可能继续摆放。
            Candidate entry{s.lines, s.dead ? int(prefix.size()) : rules::kPieceCount + 1,
                            eval::boardScore(s.board), prefix + left};
            group.insert(std::lower_bound(group.begin(), group.end(), entry), entry);
            if (group.size() > kOrdersPerFirst) group.pop_back();
            return;
        }
        for (char c : left) shortlist(play(s, c).next, without(left, c), prefix + c, group);
    }

    // 固定同一个发牌顺序，允许在多步上同时偏离 MAX。任意前缀的累计行数
    // 都是可行下界，即使后来出局也不会扣回。束宽仅影响找到的下界。
    int lookAhead(const State& root, const std::string& order, int baseline, int ceiling,
                  int width = kBeam) {
        int best = baseline;
        std::vector<State> beam{root};
        for (size_t i = 0; i < order.size() && !beam.empty(); ++i) {
            const int type = rules::pieceFromChar(order[i]);
            const int remaining = int(order.size() - i - 1);
            std::vector<State> children;
            for (const State& s : beam) {
                if (lineCeiling(s, remaining + 1) <= best) continue;
                ++result.expanded;
                for (const auto& p : reach::findPlacements(s.board, type)) {
                    const auto m = eval::simulateMove(s.board, p.pose);
                    if (m.lockOut) continue;
                    State next{m.after, s.lines + m.clearedLines};
                    best = std::max(best, next.lines);
                    if (best == ceiling) return best;
                    if (lineCeiling(next, remaining) <= best) continue;
                    next.lastValue = eval::score(m);
                    children.push_back(next);
                }
            }
            // 启发式只用于决定有限束宽下优先扩展谁。最终比较的始终是实际消行。
            std::stable_sort(children.begin(), children.end(), [](const State& a, const State& b) {
                return a.lastValue > b.lastValue;
            });
            beam.clear();
            for (const auto& child : children) {
                if (std::none_of(beam.begin(), beam.end(), [&](const State& other) {
                    return other.board == child.board;
                })) beam.push_back(child);
                if (int(beam.size()) == width) break;
            }
        }
        return best;
    }

    std::string gapPlan(const State& root, const std::string& bag) {
        std::vector<Candidate> candidates;
        for (char c : bag) {
            std::vector<Candidate> group;
            shortlist(play(root, c).next, without(bag, c), std::string(1, c), group);
            candidates.insert(candidates.end(), group.begin(), group.end());
        }
        std::sort(candidates.begin(), candidates.end());
        const int ceiling = lineCeiling(root, int(bag.size()));
        // 每组都精确保留其最小贪心消行数，所以此上界覆盖所有排列，含未入选者。
        result.gapUpper = ceiling - std::get<0>(candidates.front());
        std::string choice;
        for (const auto& item : candidates) {
            const auto& order = std::get<3>(item);
            const int greedy = std::get<0>(item);
            if (ceiling - greedy <= result.gapLower) break;
            const int gain = lookAhead(root, order, greedy, ceiling) - greedy;
            if (gain > result.gapLower) {
                result.gapLower = gain;
                choice = order;
            }
        }
        return choice;
    }

    // 当前袋保留最多 limit 个不同终局，按字典序枚举保证相同盘面结果可复现。
    void dfs(const State& s, const std::string& left, const std::string& prefix, int limit) {
        if (left.empty() || s.finished()) {
            const Key key = rank(s, prefix, evaluation);
            if (int(finals.size()) >= limit && key >= finals.rbegin()->first) return;
            for (auto it = finals.begin(); it != finals.end(); ++it) {
                if (it->second.board == s.board && it->second.lines == s.lines &&
                    it->second.dead == s.dead) {
                    if (it->first <= key) return;
                    finals.erase(it);
                    break;
                }
            }
            finals.emplace(key, s);
            if (int(finals.size()) > limit) finals.erase(std::prev(finals.end()));
            return;
        }
        if (evaluation == Evaluation::Original && int(finals.size()) == limit) {
            const auto& bound = finals.rbegin()->first;
            // 消行不会倒退。只有连最高可能堆高都到不了隐藏区时才按行数剪枝，
            // 否则仍有可能通过后续方块使玩家出局。相同行数还要比较空洞等指标。
            if (std::get<0>(bound) == 0 && s.lines > std::get<1>(bound) &&
                eval::extractFeatures(s.board).maxHeight + 4 * int(left.size()) < rules::kVisible) {
                ++result.pruned;
                return;
            }
        }
        for (char c : left) dfs(play(s, c).next, without(left, c), prefix + c, limit);
    }

    std::string plan(const State& root, const std::string& bag, bool hybrid) {
        dfs(root, bag, "", hybrid ? kTop : 1);
        auto first = finals.begin();
        std::string choice = std::get<4>(first->first);
        if (!hybrid || first->second.finished() || finals.size() == 1) return choice;

        // 候选共用同一批未来七袋，避免抽样运气左右排名。种子固定，便于复现。
        std::mt19937 rng(20261227);
        std::array<std::string, kSamples> samples;
        for (auto& seq : samples) {
            seq = rules::kPieceChars;
            std::shuffle(seq.begin(), seq.end(), rng);
        }
        // 越小越好。优先避免玩家通关，然后优先让玩家出局，再比较两袋的收益。
        using Review = std::tuple<int, int, double, Key>;
        Review best;
        bool found = false;
        for (const auto& [key, end] : finals) {
            const bool original = evaluation == Evaluation::Original;
            if (end.finished() || (original && end.lines > first->second.lines + 1)) continue;
            const auto& order = std::get<4>(key);
            int won = 0, deaths = 0, total = 0, kept = 0;
            double sum = 0;
            const Board initial = holeMask(end.board);
            for (const auto& seq : samples) {
                Board tags = initial;
                State s = end;
                for (char p : seq) {
                    const Step step = play(s, p);
                    if (original && !step.next.dead)
                        tags = advanceHoles(tags, s.board, step.pose, step.next.board);
                    s = step.next;
                    if (s.finished()) break;
                }
                won += s.lines >= kGoal;
                deaths += s.dead;
                total += s.lines - root.lines;
                if (!original && !s.finished()) sum += estimate(s, evaluation);
                if (original && !s.dead) {
                    for (auto bits : tags)
                        for (; bits; bits &= bits - 1) ++kept;
                }
            }
            // 以行数为主。平均多留一个旧洞相当于少消 0.25 行，
            // 一步偏离可追回一行相当于少消 0.125 行。系数为可调整的实验值。
            // 同生死和通关次数时，存活样本数相同，按和排序等价于按平均值排序。
            const double cost = original ? 8 * total - 2 * kept - kSamples * gap(root, order) : sum;
            const Review value{won, -deaths, cost, key};
            if (!found || value < best) {
                found = true;
                best = value;
                choice = order;
            }
        }
        return choice;
    }

private:
    Evaluation evaluation;
    eval::Weights player;
    std::map<std::tuple<Board, int, char>, Step> memo;
    std::map<Key, State> finals;
};

// 高盘面短程必败搜索。在当前袋内交替做「存在一种发块」和「所有落点都输」。
// 预算耗尽只返回未证实，不能把搜索截断当作玩家失败。
char forcedLoss(const State& s, const std::string& bag, int depth, int& budget) {
    if (depth == 0 || bag.empty() || s.lines >= kGoal) return 0;
    for (char c : bag)
        if (!rules::fits(s.board, rules::spawnPose(rules::pieceFromChar(c)))) return c;

    for (char c : bag) {
        if (budget <= 0) return 0;
        --budget;
        bool allLose = true;
        const auto left = without(bag, c);
        for (const auto& p : reach::findPlacements(s.board, rules::pieceFromChar(c))) {
            const auto m = eval::simulateMove(s.board, p.pose);
            if (m.lockOut) continue;
            const State next{m.after, s.lines + m.clearedLines};
            if (!forcedLoss(next, left, depth - 1, budget)) {
                allLose = false;
                break;
            }
        }
        if (allLose) return c;
    }
    return 0;
}
}  // namespace

int trapGap(const Board& board, const std::string& order, int lines) {
    validate(order);
    return Search{}.gap({board, lines}, order);
}

int beamGap(const Board& board, const std::string& order, int lines, int width) {
    validate(order);
    if (width < 1) throw std::invalid_argument("invalid beam width");
    Search searcher;
    const State root{board, lines};
    const int baseline = searcher.follow(root, order).lines;
    return searcher.lookAhead(root, order, baseline, lineCeiling(root, int(order.size())), width)
           - baseline;
}

Decision Planner::decide(Request req) {
    if (req.bag.empty() || req.bag.size() > rules::kPieceCount * bag::kMaxK ||
        req.committed.size() > 6 || req.lines < 0 || req.lines >= kGoal)
        throw std::invalid_argument("invalid bag, preview or lines");
    const bool deep = req.mode == Mode::Minimax2 || req.mode == Mode::Minimax3;
    if (req.bagK != 1 && !deep && req.mode != Mode::Minimax && req.mode != Mode::Random)
        throw std::invalid_argument("whole-bag planning requires K=1");
    validate(req.bag);
    validate(req.committed);
    if (req.held != '-' && rules::pieceFromChar(req.held) < 0)
        throw std::invalid_argument("invalid hold");
    bag::Bag pieces(req.bagK);
    bag::Counts counts{};
    for (char c : req.bag) ++counts[rules::pieceFromChar(c)];
    if (!pieces.restore(counts)) throw std::invalid_argument("invalid bag counts");

    // 随机模式按剩余份数抽样，不需要模拟活动块和预览队列。
    if (req.mode == Mode::Random) {
        suffix_.clear();
        static thread_local std::mt19937 rng(std::random_device{}());
        Decision random;
        random.order = rules::kPieceChars[pieces.sample(rng)];
        return random;
    }
    // 每种形状只搜索一次。跨袋递归仍使用含所有剩余份数的 pieces。
    std::sort(req.bag.begin(), req.bag.end());
    req.bag.erase(std::unique(req.bag.begin(), req.bag.end()), req.bag.end());

    Search searcher(req.evaluation, req.mode == Mode::Exact ? req.exactPlayer : eval::Weights{});
    auto& out = searcher.result;
    // 只预测已亮出的块。网页触发 draw 时活动块刚出生，暂存操作由实际状态纠正。
    const State root = searcher.follow({req.board, req.lines}, req.committed);
    const bool hybrid = req.mode == Mode::Hybrid;
    const bool cacheable = hybrid || req.mode == Mode::Gap;
    std::string available = suffix_;
    std::sort(available.begin(), available.end());
    const bool match = cacheable && expectedMode_ == req.mode && expectedEvaluation_ == req.evaluation &&
                       available == req.bag && expected_ == root.board &&
                       expectedLines_ == root.lines && expectedHold_ == req.held;
    std::string prior;
    prior.swap(suffix_);
    if (root.finished() || req.bag.size() == 1) {
        out.order = req.bag.substr(0, 1);
        return out;
    }

    if (hybrid && req.committed.empty() && eval::extractFeatures(root.board).maxHeight > kDanger) {
        int budget = 240;
        for (int depth = 1; depth <= 3; ++depth) {
            if (char piece = forcedLoss(root, req.bag, depth, budget)) {
                out.order = piece;
                out.forced = true;
                return out;
            }
        }
    }

    if (match) {
        out.order = prior;
        out.reused = true;
    } else if (req.mode == Mode::Minimax) {
        out.order = searcher.minimax(root, req.bag);
    } else if (deep) {
        const int depth = req.mode == Mode::Minimax2 ? 2 : 3;
        const auto choice = search::minimax(root.board, pieces, root.lines, depth);
        out.order = rules::kPieceChars[choice.piece];
    } else if (req.mode == Mode::Rollout) {
        out.order = searcher.rollout(root, req.bag);
    } else if (req.mode == Mode::Gap) {
        out.order = searcher.gapPlan(root, req.bag);
    } else {
        out.order = searcher.plan(root, req.bag, hybrid);
    }

    if (cacheable && out.order.size() > 1) {
        const auto next = searcher.play(root, out.order.front()).next;
        expected_ = next.board;
        expectedLines_ = next.lines;
        expectedHold_ = req.held;
        expectedMode_ = req.mode;
        expectedEvaluation_ = req.evaluation;
        suffix_ = out.order.substr(1);
    }
    return out;
}

}  // namespace dealer
