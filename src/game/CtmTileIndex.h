#pragma once

#include "core/Remap.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace tessera::game::ctm {

// 图集解析时按原规则、原贴图顺序追加。格子只作粗筛，边界仍由 UvRect::contains 决定。
class TileIndex {
    struct Source {
        std::size_t rule;
        UvRect rect;
    };
    using Bucket = std::vector<std::size_t>;
    static constexpr std::size_t kAxis = 32; // 每轴 32 格，仅在贴图较多时分配桶表。
    static constexpr std::size_t kLinearLimit = 8; // 小包直接顺序检查，省去分桶及两路合并。
    static constexpr std::size_t kMaxCells = 16; // 超出 4×4 格面积的单图只索引一次。

    std::vector<Source> mSources;
    std::vector<Bucket> mGrid;
    Bucket mWide;
    std::size_t mRules{};

    static std::size_t cell(float x) {
        // 图集边缘可能略微越界；NaN 不可直接转整数，最后的 contains 会拒绝它。
        if (!(x > 0.f)) return 0;
        if (x >= 1.f) return kAxis - 1;
        return static_cast<std::size_t>(x * kAxis);
    }

    void index(std::size_t i) {
        auto const& r = mSources[i].rect;
        auto const left = cell(r.u0 - UvRect::kTolerance), right = cell(r.u1 + UvRect::kTolerance);
        auto const top = cell(r.v0 - UvRect::kTolerance), bottom = cell(r.v1 + UvRect::kTolerance);
        if (left > right || top > bottom) return;
        if ((right - left + 1) * (bottom - top + 1) > kMaxCells) {
            mWide.push_back(i);
            return;
        }
        for (auto y = top; y <= bottom; ++y)
            for (auto x = left; x <= right; ++x) mGrid[y * kAxis + x].push_back(i);
    }

public:
    void add(std::size_t rule, std::span<UvRect const> rects) {
        if (rects.empty()) return;
        ++mRules;
        for (auto const& rect : rects) {
            mSources.push_back({rule, rect});
            if (mSources.size() <= kLinearLimit) continue;
            if (mGrid.empty()) {
                mGrid.resize(kAxis * kAxis);
                for (std::size_t i = 0; i < kLinearLimit; ++i) index(i);
            }
            index(mSources.size() - 1);
        }
    }

    std::size_t size() const { return mRules; }

    template <class Visit>
    void visit(float u, float v, Visit&& visitMatch) const {
        std::optional<std::size_t> matched;
        auto consider = [&](Source const& source) {
            if (source.rule == matched || !source.rect.contains(u, v)) return;
            matched = source.rule; // 同规则即使多个源矩形重叠，也只认第一个。
            visitMatch(source.rule, source.rect);
        };
        if (mGrid.empty()) {
            for (auto const& source : mSources) consider(source);
            return;
        }
        auto const& nearby = mGrid[cell(v) * kAxis + cell(u)];
        if (mWide.empty()) {
            for (auto i : nearby) consider(mSources[i]);
            return;
        }
        // 大矩形和局部候选按原始下标合并；同权重的优先级以及叠加次序不变。
        auto a = nearby.begin(), b = mWide.begin();
        while (a != nearby.end() || b != mWide.end()) {
            bool const local = b == mWide.end() || (a != nearby.end() && *a < *b);
            consider(mSources[local ? *a++ : *b++]);
        }
    }
};

} // namespace tessera::game::ctm
