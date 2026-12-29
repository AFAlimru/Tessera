#pragma once

#include "core/JsonDepth.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace tessera::java::baking {

// 面、状态及规则都沿用文件顺序；包里的 JSON 允许 UTF-8 BOM 和注释。
using Json = nlohmann::ordered_json;

// The first value of the text, without what follows it: Java stops reading there, so a pack with a
// "}" too many works in Java. Empty when the value does not end.
inline std::string_view firstValue(std::string_view text) {
    int  depth  = 0;
    bool quoted = false;
    for (size_t i = 0; i < text.size(); ++i) {
        char const c = text[i];
        if (quoted) {
            if (c == '\\') ++i;
            else if (c == '"') quoted = false;
        } else if (c == '"') quoted = true;
        else if (c == '/' && i + 1 < text.size() && (text[i + 1] == '/' || text[i + 1] == '*')) {
            bool const line = text[i + 1] == '/';
            size_t const end = text.find(line ? "\n" : "*/", i + 2);
            if (end == std::string_view::npos) return {};
            i = line ? end : end + 1;
        } else if (c == '{' || c == '[') ++depth;
        else if ((c == '}' || c == ']') && --depth <= 0) return depth ? std::string_view{} : text.substr(0, i + 1);
    }
    return {};
}

inline std::optional<Json> parseJson(std::optional<std::string> const& bytes) {
    if (!bytes) return std::nullopt;
    std::string_view text{*bytes};
    constexpr std::string_view kBom = "\xEF\xBB\xBF";
    if (text.starts_with(kBom)) text.remove_prefix(kBom.size());
    if (nestsTooDeep(text)) return std::nullopt;
    auto j = Json::parse(text, nullptr, false, true);
    if (j.is_discarded()) j = Json::parse(firstValue(text), nullptr, false, true);
    if (j.is_discarded()) return std::nullopt;
    return j;
}

} // namespace tessera::java::baking
