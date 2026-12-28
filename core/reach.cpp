// reach.cpp — BFS 落点搜索的实现

#include "reach.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace reach {

namespace {

using rules::Board;
using rules::Cell;
using rules::Pose;

// 姿态编号。合法姿态的形状框左上角满足 -3 <= x <= 9、-3 <= y <= 39，
// 加上偏移后放进一个 4 × 13 × 43 的数组。
constexpr int kOffset = 3;
constexpr int kSpanX = rules::kWidth + kOffset;
constexpr int kSpanY = rules::kHeight + kOffset;
constexpr int kStates = 4 * kSpanX * kSpanY;

bool inRange(const Pose& p) {
    return p.r >= 0 && p.r < 4 && p.x >= -kOffset && p.x < rules::kWidth && p.y >= -kOffset &&
           p.y < rules::kHeight;
}

int indexOf(const Pose& p) {
    return (p.r * kSpanX + p.x + kOffset) * kSpanY + p.y + kOffset;
}

constexpr Move kMoves[] = {Move::Left, Move::Right, Move::Down, Move::Drop, Move::RotateCW, Move::RotateCCW};

// 尝试一种操作，成功则修改 p
bool apply(const Board& board, Pose& p, Move m) {
    switch (m) {
        case Move::Left: return rules::tryMove(board, p, -1, 0);
        case Move::Right: return rules::tryMove(board, p, 1, 0);
        case Move::Down: return rules::tryMove(board, p, 0, 1);
        case Move::Drop: {
            int d = rules::landingDistance(board, p);
            if (d < 2) return false;  // 只下落 0 或 1 格时与"下移"重复
            p.y += d;
            return true;
        }
        case Move::RotateCW: return rules::tryRotate(board, p, 1) >= 0;
        case Move::RotateCCW: return rules::tryRotate(board, p, -1) >= 0;
    }
    return false;
}

// 落点去重用的键：4 个格子的编号（y * 10 + x，0~399）排序后拼成一个整数
uint64_t cellKey(const Pose& p) {
    std::array<int, 4> ids{};
    std::array<Cell, 4> cells = rules::absoluteCells(p);
    for (int i = 0; i < 4; ++i) ids[i] = cells[i].y * rules::kWidth + cells[i].x;
    std::sort(ids.begin(), ids.end());
    uint64_t key = 0;
    for (int id : ids) key = key << 9 | static_cast<uint64_t>(id);
    return key;
}

// 一次 BFS 的全部记录
struct Search {
    std::array<int16_t, kStates> dist;    // 到达步数，-1 表示没到过
    std::array<int16_t, kStates> parent;  // 上一个姿态的编号，出生姿态为 -1
    std::array<Move, kStates> how;        // 从上一个姿态走过来用的操作
    std::vector<Pose> order;              // 按访问先后排列的姿态（步数从小到大）
};

void bfs(const Board& board, int type, Search& s) {
    s.dist.fill(-1);
    s.order.clear();
    Pose start = rules::spawnPose(type);
    if (!rules::fits(board, start)) return;
    int k0 = indexOf(start);
    s.dist[k0] = 0;
    s.parent[k0] = -1;
    s.order.push_back(start);
    for (size_t head = 0; head < s.order.size(); ++head) {
        const Pose p = s.order[head];
        const int kp = indexOf(p);
        for (Move m : kMoves) {
            Pose q = p;
            if (!apply(board, q, m)) continue;
            const int kq = indexOf(q);
            if (s.dist[kq] >= 0) continue;
            s.dist[kq] = static_cast<int16_t>(s.dist[kp] + 1);
            s.parent[kq] = static_cast<int16_t>(kp);
            s.how[kq] = m;
            s.order.push_back(q);
        }
    }
}

}  // namespace

std::vector<Placement> findPlacements(const Board& board, int type) {
    Search s;
    bfs(board, type, s);
    std::vector<Placement> result;
    std::vector<uint64_t> keys;
    for (const Pose& p : s.order) {  // 按步数从小到大，先遇到的就是步数最少的
        if (!rules::grounded(board, p)) continue;
        uint64_t key = cellKey(p);
        if (std::find(keys.begin(), keys.end(), key) != keys.end()) continue;
        keys.push_back(key);
        result.push_back({p, s.dist[indexOf(p)]});
    }
    return result;
}

bool findPath(const Board& board, int type, const Pose& target, std::vector<Move>& path) {
    path.clear();
    if (target.type != type || !inRange(target) || !rules::fits(board, target)) return false;
    Search s;
    bfs(board, type, s);
    int k = indexOf(target);
    if (s.dist[k] < 0) {
        // 这个姿态没到过，再找占据格子相同的姿态
        k = -1;
        uint64_t key = cellKey(target);
        for (const Pose& p : s.order) {
            if (cellKey(p) == key) {
                k = indexOf(p);
                break;
            }
        }
        if (k < 0) return false;
    }
    for (; s.parent[k] >= 0; k = s.parent[k]) path.push_back(s.how[k]);
    std::reverse(path.begin(), path.end());
    return true;
}

}  // namespace reach
