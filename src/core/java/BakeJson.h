#pragma once

#include "core/JsonDepth.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace tessera::java::baking {

// 面、状态及规则都沿用文件顺序；包里的 JSON 允许 UTF-8 BOM 和注释。
using Json = nlohmann::ordered_json;

inline std::optional<Json> parseJson(std::optional<std::string> const& bytes) {
    if (!bytes) return std::nullopt;
    std::string_view text{*bytes};
    constexpr std::string_view kBom = "\xEF\xBB\xBF";
    if (text.starts_with(kBom)) text.remove_prefix(kBom.size());
    if (nestsTooDeep(text)) return std::nullopt;
    auto j = Json::parse(text, nullptr, false, true);
    if (j.is_discarded()) return std::nullopt;
    return j;
}

} // namespace tessera::java::baking
