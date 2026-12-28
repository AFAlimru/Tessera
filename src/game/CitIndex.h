#pragma once

#include "core/item/Cit.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace tessera::game::items {

// 只缓存每种物品可能命中的规则。名字、耐久、附魔等仍按当前物品栈逐次判定。
class CitIndex {
    struct Live {
        cit::Rule rule;
        std::string sprite;
    };
    std::vector<Live> mRules;
    std::unordered_map<std::string, std::vector<std::size_t>> mByItem;

public:
    void add(cit::Rule rule, std::string sprite) {
        auto const index = mRules.size();
        for (auto const& id : rule.items) {
            auto& list = mByItem[id];
            if (list.empty() || list.back() != index) list.push_back(index);
        }
        mRules.push_back({std::move(rule), std::move(sprite)});
    }

    void sortByWeight() {
        for (auto& [id, list] : mByItem) {
            // 文件按字典序载入；同权重保持原文件顺序，绝不按哈希表顺序选中规则。
            std::stable_sort(list.begin(), list.end(), [&](auto a, auto b) {
                return mRules[a].rule.weight > mRules[b].rule.weight;
            });
        }
    }

    std::size_t size() const { return mRules.size(); }
    bool empty() const { return mRules.empty(); }

    std::string const* match(cit::Facts const& facts) const {
        auto const it = mByItem.find(facts.id);
        if (it == mByItem.end()) return nullptr;
        for (auto i : it->second)
            if (cit::matches(mRules[i].rule, facts)) return &mRules[i].sprite;
        return nullptr;
    }
};

} // namespace tessera::game::items
