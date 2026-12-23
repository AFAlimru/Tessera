#pragma once

// Java/Bedrock 的 `start_height`（HeightProvider）解析 —— worldgen.json 与数据包两条加载路径共用。
#include "structures/StructureDef.h"

#include <nlohmann/json.hpp>

namespace rupina::structures {

// obj = structure 的 start_height 对象。成功返回 true 并写 out（绝对高度闭区间）。
inline bool readStartHeightProvider(nlohmann::json const& obj, StartHeightRange& out) {
    if (!obj.is_object()) return false;
    auto const absoluteOf = [](nlohmann::json const& node, int& value) {
        if (!node.is_object()) return false;
        auto const it = node.find("absolute");
        if (it == node.end() || !it->is_number_integer()) return false;
        value = it->get<int>();
        return true;
    };

    int value = 0;
    if (absoluteOf(obj, value)) {   // ③ 单值 absolute
        out = StartHeightRange{value, value};
        return true;
    }
    // ①② 的区间成员：扁平式直接在 obj 里，嵌套式在 obj["uniform"] 里。两种都试一遍，
    // 顺序只影响"哪种写法优先"，不会让同一份数据解出两个不同结果。
    nlohmann::json const* sources[2] = {&obj, nullptr};
    auto const            uniform    = obj.find("uniform");
    if (uniform != obj.end() && uniform->is_object()) sources[1] = &*uniform;

    for (nlohmann::json const* node : sources) {
        if (!node) continue;
        auto const lo = node->find("min_inclusive");
        auto const hi = node->find("max_inclusive");
        if (lo == node->end() || hi == node->end()) continue;
        int mn = 0;
        int mx = 0;
        if (!absoluteOf(*lo, mn) || !absoluteOf(*hi, mx)) continue;
        out = StartHeightRange{mn, mx};
        return true;
    }
    return false;
}

} // namespace rupina::structures
