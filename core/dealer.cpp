// C++ 发块入口，由 AI 辅助编写。每次请求仅返回一个尚未承诺的方块。
// DEAL <bag> <board> [<lines> <active+next|-> <hold|-> <mode> [K]]
// 旧版两参数协议默认使用无预览的 Hybrid。
#include "planner.h"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
dealer::Request parse(const std::string& line) {
    std::istringstream input(line);
    dealer::Request req;
    std::string command, cells, error;
    if (!(input >> command >> req.bag >> cells) || command != "DEAL")
        throw std::invalid_argument("expected DEAL bag board");
    if (!rules::parseBoard(cells, req.board, error)) throw std::invalid_argument(error);

    input >> std::ws;
    if (!input.eof()) {
        std::string held, mode, extra;
        if (!(input >> req.lines >> req.committed >> held >> mode) || held.size() != 1)
            throw std::invalid_argument("expected lines queue hold mode [K]");
        input >> std::ws;
        if (!input.eof() && (!(input >> req.bagK) || input >> extra))
            throw std::invalid_argument("expected one integer K");
        if (req.committed == "-") req.committed.clear();
        req.held = held.front();
        if (mode == "minimax") req.mode = dealer::Mode::Minimax;
        else if (mode == "minimax2") req.mode = dealer::Mode::Minimax2;
        else if (mode == "minimax3") req.mode = dealer::Mode::Minimax3;
        else if (mode == "random") req.mode = dealer::Mode::Random;
        else if (mode == "rollout") req.mode = dealer::Mode::Rollout;
        else if (mode == "exact") req.mode = dealer::Mode::Exact;
        else if (mode == "gap") req.mode = dealer::Mode::Gap;
        else if (mode != "hybrid") throw std::invalid_argument("unknown mode");
    }
    return req;
}
}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    dealer::Planner planner;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "QUIT") break;
        try {
            const auto decision = planner.decide(parse(line));
            std::cout << "OK " << decision.order.front() << '\n';
        } catch (const std::exception& e) {
            std::cout << "ERR " << e.what() << '\n';
        }
        std::cout.flush();
    }
}
