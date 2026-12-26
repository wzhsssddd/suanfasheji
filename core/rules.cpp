// rules.cpp — 基础规则的实现，每一段都对应 tetris.html 中的同名代码

#include "rules.h"

namespace rules {

namespace {

// 出生朝向的形状，对应网页 SPAWN
const char* const kSpawnRows[kPieceCount][4] = {
    {"....", "IIII", "....", "...."},  // I
    {"J..", "JJJ", "..."},             // J
    {"..L", "LLL", "..."},             // L
    {"OO", "OO"},                      // O
    {".SS", "SS.", "..."},             // S
    {".T.", "TTT", "..."},             // T
    {"ZZ.", ".ZZ", "..."},             // Z
};

using ShapeTable = std::array<std::array<std::array<Cell, 4>, 4>, kPieceCount>;

// 对应网页 SHAPES 的生成：逐格读出出生形状，每转一次 (x, y) -> (n-1-y, x)，O 不转
ShapeTable buildShapes() {
    ShapeTable table{};
    for (int t = 0; t < kPieceCount; ++t) {
        int n = 0;
        while (n < 4 && kSpawnRows[t][n] != nullptr) ++n;
        std::array<Cell, 4> cells{};
        int k = 0;
        for (int y = 0; y < n; ++y)
            for (int x = 0; kSpawnRows[t][y][x] != '\0'; ++x)
                if (kSpawnRows[t][y][x] != '.') cells[k++] = {x, y};
        for (int r = 0; r < 4; ++r) {
            table[t][r] = cells;
            if (t != O)
                for (Cell& c : cells) c = {n - 1 - c.y, c.x};
        }
    }
    return table;
}

// SRS 踢墙表，对应网页 JLSTZ_KICKS / I_KICKS。
// 下标为 [起始朝向][转动方向 0=顺时针 1=逆时针][尝试序号]。
// 表中 dy 以向上为正，使用时要换成棋盘坐标 y - dy。
const Cell kJlstzKicks[4][2][5] = {
    {{{0, 0}, {-1, 0}, {-1, 1}, {0, -2}, {-1, -2}},   // 0->1
     {{0, 0}, {1, 0}, {1, 1}, {0, -2}, {1, -2}}},     // 0->3
    {{{0, 0}, {1, 0}, {1, -1}, {0, 2}, {1, 2}},       // 1->2
     {{0, 0}, {1, 0}, {1, -1}, {0, 2}, {1, 2}}},      // 1->0
    {{{0, 0}, {1, 0}, {1, 1}, {0, -2}, {1, -2}},      // 2->3
     {{0, 0}, {-1, 0}, {-1, 1}, {0, -2}, {-1, -2}}},  // 2->1
    {{{0, 0}, {-1, 0}, {-1, -1}, {0, 2}, {-1, 2}},    // 3->0
     {{0, 0}, {-1, 0}, {-1, -1}, {0, 2}, {-1, 2}}},   // 3->2
};
const Cell kIKicks[4][2][5] = {
    {{{0, 0}, {-2, 0}, {1, 0}, {-2, -1}, {1, 2}},    // 0->1
     {{0, 0}, {-1, 0}, {2, 0}, {-1, 2}, {2, -1}}},   // 0->3
    {{{0, 0}, {-1, 0}, {2, 0}, {-1, 2}, {2, -1}},    // 1->2
     {{0, 0}, {2, 0}, {-1, 0}, {2, 1}, {-1, -2}}},   // 1->0
    {{{0, 0}, {2, 0}, {-1, 0}, {2, 1}, {-1, -2}},    // 2->3
     {{0, 0}, {1, 0}, {-2, 0}, {1, -2}, {-2, 1}}},   // 2->1
    {{{0, 0}, {1, 0}, {-2, 0}, {1, -2}, {-2, 1}},    // 3->0
     {{0, 0}, {-2, 0}, {1, 0}, {-2, -1}, {1, 2}}},   // 3->2
};

}  // namespace

int pieceFromChar(char c) {
    for (int t = 0; t < kPieceCount; ++t)
        if (kPieceChars[t] == c) return t;
    return -1;
}

bool parseBoard(const std::string& text, Board& board, std::string& error) {
    if (text.size() != static_cast<size_t>(kWidth * kHeight)) {
        error = "盘面应为 400 个字符，实际为 " + std::to_string(text.size());
        return false;
    }
    board.fill(0);
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            char c = text[y * kWidth + x];
            if (c == '#') board[y] |= static_cast<uint16_t>(1u << x);
            else if (c != '.') {
                error = std::string("盘面含有非法字符 ") + c;
                return false;
            }
        }
    }
    return true;
}

std::string boardToString(const Board& board) {
    std::string text;
    text.reserve(kWidth * kHeight);
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x) text += (board[y] >> x & 1) ? '#' : '.';
    return text;
}

const std::array<Cell, 4>& shapeCells(int type, int r) {
    static const ShapeTable table = buildShapes();
    return table[type][r];
}

std::array<Cell, 4> absoluteCells(const Pose& p) {
    std::array<Cell, 4> cells = shapeCells(p.type, p.r);
    for (Cell& c : cells) c = {p.x + c.x, p.y + c.y};
    return cells;
}

bool occupied(const Board& board, int x, int y) {
    if (x < 0 || x >= kWidth || y < 0 || y >= kHeight) return true;
    return board[y] >> x & 1;
}

bool fits(const Board& board, const Pose& p) {
    for (const Cell& c : absoluteCells(p))
        if (occupied(board, c.x, c.y)) return false;
    return true;
}

Pose spawnPose(int type) {
    return {type, 0, type == O ? 4 : 3, kHidden - 1};
}

bool tryMove(const Board& board, Pose& p, int dx, int dy) {
    Pose next{p.type, p.r, p.x + dx, p.y + dy};
    if (!fits(board, next)) return false;
    p = next;
    return true;
}

int tryRotate(const Board& board, Pose& p, int step) {
    int r = ((p.r + step) % 4 + 4) % 4;
    // O 块只尝试原地，朝向编号照常变化（与网页一致）
    if (p.type == O) {
        Pose next{p.type, r, p.x, p.y};
        if (!fits(board, next)) return -1;
        p = next;
        return 0;
    }
    int dir = (r == (p.r + 1) % 4) ? 0 : 1;
    const Cell* kicks = (p.type == I ? kIKicks : kJlstzKicks)[p.r][dir];
    for (int k = 0; k < 5; ++k) {
        Pose next{p.type, r, p.x + kicks[k].x, p.y - kicks[k].y};
        if (fits(board, next)) {
            p = next;
            return k;
        }
    }
    return -1;
}

int landingDistance(const Board& board, const Pose& p) {
    int d = 0;
    while (fits(board, {p.type, p.r, p.x, p.y + d + 1})) ++d;
    return d;
}

Pose hardDrop(const Board& board, const Pose& p) {
    return {p.type, p.r, p.x, p.y + landingDistance(board, p)};
}

bool grounded(const Board& board, const Pose& p) {
    return !fits(board, {p.type, p.r, p.x, p.y + 1});
}

bool lockOut(const Pose& p) {
    for (const Cell& c : absoluteCells(p))
        if (c.y >= kHidden) return false;
    return true;
}

Spin spinType(const Board& board, const Pose& p, int lastKick) {
    if (p.type != T || lastKick < 0) return Spin::None;
    int x = p.x + 1, y = p.y + 1;  // T 的中心格
    // 四个角，顺序：左上、右上、右下、左下
    bool corners[4] = {occupied(board, x - 1, y - 1), occupied(board, x + 1, y - 1),
                       occupied(board, x + 1, y + 1), occupied(board, x - 1, y + 1)};
    int count = corners[0] + corners[1] + corners[2] + corners[3];
    if (count < 3) return Spin::None;
    // 朝向一侧的两个角都被占，或用了最后一个踢墙位置，算完整 T-spin
    if ((corners[p.r] && corners[(p.r + 1) % 4]) || lastKick == 4) return Spin::Full;
    return Spin::Mini;
}

int lockPiece(Board& board, const Pose& p, int* erodedCells) {
    const auto cells = absoluteCells(p);
    for (const Cell& c : cells) board[c.y] |= static_cast<uint16_t>(1u << c.x);
    if (erodedCells) {
        *erodedCells = 0;
        for (const Cell& c : cells)
            if (board[c.y] == kFullRow) ++(*erodedCells);
    }
    // 从下往上把未满的行依次往下压，顶部补空行
    int write = kHeight - 1;
    for (int y = kHeight - 1; y >= 0; --y)
        if (board[y] != kFullRow) board[write--] = board[y];
    int cleared = write + 1;
    while (write >= 0) board[write--] = 0;
    return cleared;
}

}  // namespace rules
