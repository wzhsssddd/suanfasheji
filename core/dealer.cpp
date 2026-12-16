// dealer.cpp — C++ 发块程序（由 AI 辅助编写）
//
// 由 policy.py 启动并常驻，通过标准输入 / 输出通信，一行请求对应一行回复：
//
//   请求  DEAL <可选块> <盘面>
//         可选块：网页 remainingBag 中的字母，例如 IJLOSTZ
//         盘面：40 行 × 10 列共 400 个字符，从上到下逐行排列，'.' 为空，'#' 为已锁定的块
//   回复  OK <块字母>
//         ERR <原因>
//   请求  QUIT   结束程序
//
// 当前策略与原 Python 示例相同：从可选块中随机选一个（随机七袋由网页维护）。
// 盘面已解析好但暂未使用，留给后续的发块算法。

#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>
#include <sstream>
#include <string>

namespace {

constexpr int kWidth = 10;
constexpr int kHeight = 40;  // 前 20 行为隐藏区，与 tetris.html 一致
const std::string kTypes = "IJLOSTZ";

struct Request {
    std::string candidates;                // 可选块
    std::array<uint16_t, kHeight> board{};  // 每行一个 10 位整数，第 x 位表示第 x 列
};

bool parseRequest(const std::string& line, Request& req, std::string& error) {
    std::istringstream in(line);
    std::string command, cells;
    if (!(in >> command) || command != "DEAL") {
        error = "未知命令";
        return false;
    }
    if (!(in >> req.candidates >> cells)) {
        error = "请求缺少可选块或盘面";
        return false;
    }
    for (char c : req.candidates) {
        if (kTypes.find(c) == std::string::npos) {
            error = std::string("非法的方块字母 ") + c;
            return false;
        }
    }
    if (cells.size() != static_cast<size_t>(kWidth * kHeight)) {
        error = "盘面应为 400 个字符，实际为 " + std::to_string(cells.size());
        return false;
    }
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            char c = cells[y * kWidth + x];
            if (c == '#') req.board[y] |= static_cast<uint16_t>(1u << x);
            else if (c != '.') {
                error = std::string("盘面含有非法字符 ") + c;
                return false;
            }
        }
    }
    return true;
}

// 发块策略：目前从可选块中均匀随机选择
char choosePiece(const Request& req, std::mt19937& rng) {
    std::uniform_int_distribution<size_t> pick(0, req.candidates.size() - 1);
    return req.candidates[pick(rng)];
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
        if (parseRequest(line, req, error)) std::cout << "OK " << choosePiece(req, rng) << '\n';
        else std::cout << "ERR " << error << '\n';
        std::cout.flush();  // 每次回复后立即刷新，Python 端才能读到
    }
    return 0;
}
