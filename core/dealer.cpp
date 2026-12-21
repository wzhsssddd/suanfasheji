// dealer.cpp — C++ 发块程序
//
// 由 policy.py 启动并常驻，通过标准输入 / 输出通信，一行请求对应一行回复：
//
//   请求  DEAL <可选块> <盘面>（每局首发用 OPEN）
//         可选块：网页 remainingBag 中的字母，例如 IJLOSTZ
//         盘面：40 行 × 10 列共 400 个字符，从上到下逐行排列，'.' 为空，'#' 为已锁定的块
//   回复  OK <块字母> <按 IJLOSTZ 顺序排列的七个预测分，X 代表必死>
//         ERR <原因>
//   请求  QUIT   结束程序
//
// 只考虑当前一块，选玩家最佳落点评分最低的形状。

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <string>

#include "reach.h"

namespace {

struct Request {
    bool opening = false;
    std::string candidates;  // 可选块
    rules::Board board{};    // 盘面，格式见 rules.h
};

bool parseRequest(const std::string& line, Request& req, std::string& error) {
    std::istringstream in(line);
    std::string command, cells;
    if (!(in >> command) || (command != "DEAL" && command != "OPEN")) {
        error = "未知命令";
        return false;
    }
    req.opening = command == "OPEN";
    if (!(in >> req.candidates >> cells)) {
        error = "请求缺少可选块或盘面";
        return false;
    }
    for (char c : req.candidates) {
        if (rules::pieceFromChar(c) < 0) {
            error = std::string("非法的方块字母 ") + c;
            return false;
        }
    }
    return rules::parseBoard(cells, req.board, error);
}

// 与网页 evaluateBoard 一致，传入消行后的棋盘和本次消行数。
int evaluateBoard(const rules::Board& board, int lines) {
    int holes = 0, roughness = 0, height = 0, previous = 0;
    for (int x = 0; x < rules::kWidth; ++x) {
        int column = 0;
        for (int y = 0; y < rules::kHeight; ++y) {
            if (board[y] & (1u << x)) {
                if (column == 0) column = rules::kHeight - y;
            } else if (column > 0) {
                ++holes;
            }
        }
        if (x > 0) {
            int excess = std::max(0, std::abs(column - previous) - 1);
            roughness += excess * excess;
        }
        height = std::max(height, column);
        previous = column;
    }
    return 100 * lines - 150 * holes - 5 * roughness - 2 * height * height;
}

int bestPlacementScore(const rules::Board& board, int type) {
    // 出生被挡或所有落点都锁定出界时，保留最低分。
    int best = std::numeric_limits<int>::lowest();
    for (const auto& placement : reach::findPlacements(board, type)) {
        if (rules::lockOut(placement.pose)) continue;
        auto next = board;
        int lines = rules::lockPiece(next, placement.pose);
        best = std::max(best, evaluateBoard(next, lines));
    }
    return best;
}

using Scores = std::array<int, rules::kPieceCount>;

char choosePiece(const Request& req, const Scores& scores, std::mt19937& rng) {
    int worst = std::numeric_limits<int>::max();
    std::string tied;
    for (char piece : req.candidates) {
        // 首发时所有候选等概率，实际预测分照常返回给网页。
        int score = req.opening ? 0 : scores[rules::pieceFromChar(piece)];
        if (score < worst) {
            worst = score;
            tied.clear();
        }
        if (score == worst) tied.push_back(piece);
    }
    std::uniform_int_distribution<size_t> pick(0, tied.size() - 1);
    return tied[pick(rng)];
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::mt19937 rng(std::random_device{}() ^
                     static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "QUIT") break;
        Request req;
        std::string error;
        if (parseRequest(line, req, error)) {
            Scores scores{};
            for (int type = 0; type < rules::kPieceCount; ++type)
                scores[type] = bestPlacementScore(req.board, type);
            std::cout << "OK " << choosePiece(req, scores, rng);
            for (int score : scores) {
                if (score == std::numeric_limits<int>::lowest()) std::cout << " X";
                else std::cout << ' ' << score;
            }
            std::cout << '\n';
        } else std::cout << "ERR " << error << '\n';
        std::cout.flush();  // 每次回复后立即刷新，Python 端才能读到
    }
    return 0;
}
