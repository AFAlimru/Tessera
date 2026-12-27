#pragma once

#include "core/java/BakeJson.h"

#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <string_view>

namespace tessera::java::baking {

// SG 负责选择目标方块；旧数据只给出名称，未保留决定铁轨模型的状态。
// 仅给这四种方块补充绘制条件，不改 SG 映射表或游戏世界里的状态。
inline bool railConditions(std::string_view block, std::map<std::string, std::string> const& state,
                           std::map<std::string, Json>& when) {
    bool const plain = block == "rail";
    if (!plain && block != "powered_rail" && block != "activator_rail" && block != "detector_rail") return true;
    // 26.60 客户端 SDK RailDirection，前六种是直线/坡道，后四种仅普通铁轨有效。
    constexpr std::array<std::string_view, 10> shapes{
        "north_south", "east_west", "ascending_east", "ascending_west", "ascending_north", "ascending_south",
        "south_east", "south_west", "north_west", "north_east"
    };
    constexpr auto firstCurve = 6;
    auto const shape = state.find("shape");
    if (shape == state.end()) return false;
    auto const it = std::ranges::find(shapes, shape->second);
    if (it == shapes.end() || (!plain && it - shapes.begin() >= firstCurve)) return false;
    when.try_emplace("rail_direction", static_cast<int>(it - shapes.begin()));
    if (plain) return true;
    auto const powered = state.find("powered");
    if (powered == state.end() || (powered->second != "true" && powered->second != "false")) return false;
    when.try_emplace("rail_data_bit", powered->second == "true");
    return true;
}

} // namespace tessera::java::baking
