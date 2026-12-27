#include "../core/bag.h"

#include <cassert>
#include <iostream>
#include <stdexcept>

using namespace rules;

int main() {
    std::mt19937 rng(20261227);
    // 无约束下允许连续发同一块，始终保留七种等权候选。
    bag::Bag freeBag(0);
    for (int i = 0; i < 100; ++i) assert(freeBag.take(I));
    assert(freeBag.size() == 7 && freeBag.candidates().size() == 7);
    assert(!freeBag.restore({1,1,1,0,1,1,1}));

    // 多次跨袋，每一整袋的每种形状都恰好发 K 次。
    for (int k : {1, 2, 3, 10}) {
        bag::Bag b(k);
        for (int round = 0; round < 5; ++round) {
            bag::Counts seen{};
            for (int left = 7*k; left > 0; --left) {
                assert(b.size() == left);
                auto p = b.sample(rng);
                assert(b.contains(p) && b.take(p));
                ++seen[p];
            }
            for (int n : seen) assert(n == k);
            assert(b.size() == 7*k);
        }
    }

    // 计数为 IIS 的袋子只有两个搜索分支，随机抽取时 I 占两份。
    bag::Bag parent(2);
    assert(parent.restore({2,0,0,0,1,0,0}));
    assert(parent.candidates() == std::vector<Piece>({I,S}));
    int drawsI = 0;
    for (int i = 0; i < 12000; ++i) {
        auto p = parent.sample(rng);
        assert(p == I || p == S);
        drawsI += p == I;
    }
    assert(drawsI > 7600 && drawsI < 8400);
    auto child = parent;
    assert(child.take(I) && child.contains(I));
    assert(child.take(I) && !child.contains(I));
    assert(!child.take(I) && child.size() == 1);
    assert(child.take(S) && child.size() == 14);
    assert(child.take(S));  // 跨袋可连续发 S
    assert(parent.size() == 3 && parent.counts()[I] == 2);

    // 非法快照不得改变已有状态。
    assert(!parent.restore({}));
    assert(!parent.restore({3,0,0,0,0,0,0}));
    assert(!parent.restore({-1,1,0,0,0,0,0}));
    assert(!parent.take(-1) && !parent.take(kPieceCount));
    assert(parent.size() == 3);
    for (int k : {-1, 11}) {
        try {
            bag::Bag invalid(k);
            assert(false && "invalid K accepted");
        } catch (const std::invalid_argument&) {
            // 越界的 K 应在创建袋子时被拒绝。
        }
    }
    std::cout << "bag tests passed\n";
}
