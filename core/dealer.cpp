// dealer.cpp — C++ 发块程序
//
// 由 policy.py 启动并常驻，通过标准输入 / 输出通信，一行请求对应一行回复：
//
//   请求  DEAL_K 或 MIN_K，后接 <K> <累计消行> <I J L O S T Z 七个计数> <盘面>
//         DEAL_K 按份数随机抽取。MIN_K 可在盘面后附加搜索回合数 1 至 3，默认 1。
//         盘面：40 行 × 10 列共 400 个字符，从上到下逐行排列，'.' 为空，'#' 为已锁定的块
//   回复  OK <块字母>
//         ERR <原因>
//   请求  QUIT   结束程序
//
// 网页负责扣除真实发出的块。每个请求自带袋子快照，不跨请求维护状态。

#include <chrono>
#include <iostream>
#include <random>
#include <sstream>
#include <string>

#include "bag.h"
#include "search.h"

namespace {

struct Request {
    bool minimax = false;
    int depth = 1;
    bag::Bag pieces;
    int lines = 0;
    rules::Board board{};    // 盘面，格式见 rules.h
};

bool parseRequest(const std::string& line, Request& req, std::string& error) {
    std::istringstream in(line);
    std::string command, cells;
    if (!(in >> command) || (command != "DEAL_K" && command != "MIN_K")) {
        error = "未知命令";
        return false;
    }
    req.minimax = command == "MIN_K";
    int k;
    if (!(in >> k >> req.lines) || !bag::validK(k) || req.lines < 0 || req.lines >= 150) {
        error = "K 或累计消行数无效";
        return false;
    }
    bag::Counts counts{};
    for (int& n : counts) {
        if (!(in >> n)) {
            error = "需要七个方块计数";
            return false;
        }
    }
    req.pieces = bag::Bag(k);
    if (!req.pieces.restore(counts)) {
        error = "剩余数量与袋子规则不符";
        return false;
    }
    if (!(in >> cells)) {
        error = "盘面缺失";
        return false;
    }
    std::string extra;
    if (req.minimax && (in >> extra)) {
        if (extra.size() != 1 || extra[0] < '1' || extra[0] > '3') {
            error = "搜索回合数应为 1 至 3 的整数";
            return false;
        }
        req.depth = extra[0] - '0';
    }
    if (in >> extra) {
        error = "请求字段过多";
        return false;
    }
    return rules::parseBoard(cells, req.board, error);
}

char choosePiece(const Request& req, std::mt19937& rng) {
    const auto piece = req.minimax
        ? search::minimax(req.board, req.pieces, req.lines, req.depth).piece
        : req.pieces.sample(rng);
    return rules::kPieceChars[piece];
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
