// rules.h — 俄罗斯方块基础规则（照搬 tetris.html，两边必须保持一致）
//
// 坐标约定与网页相同：
//   棋盘 10 列 × 40 行，x 向右、y 向下；第 0~19 行是看不见的隐藏区，第 20~39 行是可见区。
//   方块姿态 Pose = (种类, 朝向 r, 左上角 x, y)，格子位置 = (x, y) + 形状表中的相对坐标。
//   旋转使用 SRS 规则与踢墙表。
//
// 这里只有规则本身（碰撞、移动、旋转踢墙、硬降、锁定消行、T-spin 判定），
// 不含计分、锁定延迟、Hold 等与发块算法无关的内容。

#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace rules {

constexpr int kWidth = 10;
constexpr int kHidden = 20;                  // 隐藏行数
constexpr int kVisible = 20;                 // 可见行数
constexpr int kHeight = kHidden + kVisible;  // 总行数 40
constexpr uint16_t kFullRow = (1u << kWidth) - 1;

// 方块种类，顺序与网页 TYPES 相同
enum Piece : int { I, J, L, O, S, T, Z };
constexpr int kPieceCount = 7;
constexpr char kPieceChars[] = "IJLOSTZ";

// 字母转种类编号，非法字母返回 -1
int pieceFromChar(char c);

// 棋盘：board[y] 的第 x 位为 1 表示该格已被占据
using Board = std::array<uint16_t, kHeight>;

struct Cell {
    int x, y;
};

struct Pose {
    int type;  // Piece
    int r;     // 朝向 0~3，0 为出生朝向，每次顺时针转 +1
    int x, y;  // 形状框左上角在棋盘上的位置
};

// 解析 400 个字符的盘面（'.' 空，'#' 占据，从上到下逐行）；失败时写入 error
bool parseBoard(const std::string& text, Board& board, std::string& error);
std::string boardToString(const Board& board);

// 形状表：某种类在某朝向下 4 个格子的相对坐标
const std::array<Cell, 4>& shapeCells(int type, int r);
// 某姿态下 4 个格子在棋盘上的绝对坐标
std::array<Cell, 4> absoluteCells(const Pose& p);

// 越界或已被占据都算"占据"
bool occupied(const Board& board, int x, int y);
// 姿态是否合法（4 个格子都不冲突）
bool fits(const Board& board, const Pose& p);

// 出生姿态：朝向 0，x = 3（O 为 4），y = 19
Pose spawnPose(int type);

// 平移 (dx, dy)，成功则修改 p 并返回 true
bool tryMove(const Board& board, Pose& p, int dx, int dy);

// 旋转 step 步（+1 顺时针，-1 逆时针），按 SRS 踢墙表依次尝试。
// 成功则修改 p 并返回所用踢墙序号 0~4；全部失败返回 -1，p 不变。
int tryRotate(const Board& board, Pose& p, int step);

// 能继续下落的格数
int landingDistance(const Board& board, const Pose& p);
// 硬降后的姿态
Pose hardDrop(const Board& board, const Pose& p);
// 是否已经落地（再下落一格就冲突）
bool grounded(const Board& board, const Pose& p);

// 锁定出界：4 个格子都在隐藏区，此时游戏结束
bool lockOut(const Pose& p);

// T-spin 判定，lastKick 为最后一次操作是旋转时的踢墙序号，不是旋转则传 -1
enum class Spin { None, Mini, Full };
Spin spinType(const Board& board, const Pose& p, int lastKick);

// 把方块写入棋盘并消除满行，返回消除行数
// 可选输出 erodedCells 记录本次方块随满行消除的格子数（0~4）。
int lockPiece(Board& board, const Pose& p, int* erodedCells = nullptr);

}  // namespace rules
