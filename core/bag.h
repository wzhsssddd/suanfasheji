// 7K 袋。网页持有真实状态，搜索分支按值复制 Bag 后再取块。
#pragma once

#include "rules.h"

#include <array>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>

namespace bag {

using Counts = std::array<int, rules::kPieceCount>;  // IJLOSTZ
constexpr int kMaxK = 10;  // 与 policy.py 中的 MAX_K 保持一致
constexpr bool validK(int k) { return k >= 0 && k <= kMaxK; }

class Bag {
public:
    explicit Bag(int k = 1) : k_(k) {
        if (!validK(k)) throw std::invalid_argument("K 超出允许范围");
        refill();
    }

    int k() const { return k_; }
    const Counts& counts() const { return counts_; }
    // 无约束模式用七个等权候选表示，每次抽取后状态不变。
    int size() const { return std::accumulate(counts_.begin(), counts_.end(), 0); }

    // 从发块前的快照恢复。空袋在取走上一块时就应当已经补满。
    bool restore(const Counts& counts) {
        bool nonempty = false;
        for (int n : counts) {
            if (k_ == 0 && n != 1) return false;
            if (k_ > 0 && (n < 0 || n > k_)) return false;
            if (n > 0) nonempty = true;
        }
        if (!nonempty) return false;
        counts_ = counts;
        return true;
    }

    bool contains(int type) const {
        return type >= 0 && type < rules::kPieceCount && counts_[type] > 0;
    }

    // 每种形状只返回一次，可直接用作无预览对抗搜索的下一块候选。
    std::vector<rules::Piece> candidates() const {
        std::vector<rules::Piece> result;
        for (int i = 0; i < rules::kPieceCount; ++i)
            if (contains(i)) result.push_back(static_cast<rules::Piece>(i));
        return result;
    }

    bool take(int type) {
        if (!contains(type)) return false;
        if (k_ > 0) {
            --counts_[type];
            if (size() == 0) refill();
        }
        return true;
    }

    // 只选不扣。随机抽取按剩余份数加权，例如 IIS 中 I 的概率为 2/3。
    rules::Piece sample(std::mt19937& rng) const {
        std::uniform_int_distribution<int> pick(0, size() - 1);
        auto slot = pick(rng);
        for (int i = 0; i < rules::kPieceCount; ++i) {
            if (slot < counts_[i]) return static_cast<rules::Piece>(i);
            slot -= counts_[i];
        }
        throw std::logic_error("袋子数量异常");
    }

private:
    void refill() { counts_.fill(k_ == 0 ? 1 : k_); }
    int k_;
    Counts counts_{};
};

}  // namespace bag
