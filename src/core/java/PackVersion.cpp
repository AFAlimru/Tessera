#include "core/java/PackVersion.h"

#include <nlohmann/json.hpp>

namespace tessera::java {
namespace {
using Json = nlohmann::json;

int major(Json const& value) {
    if (value.is_number_integer()) return value.get<int>();
    if (value.is_array() && !value.empty() && value[0].is_number_integer()) return value[0].get<int>();
    return 0;
}

// supported_formats 的数组写法是 [min, max]（例如 [1, 9999]）：上界在最后一个整数，
// 不能沿用 major() 取首个元素的含义。
int lastInteger(Json const& value) {
    if (value.is_number_integer()) return value.get<int>();
    if (value.is_array())
        for (auto it = value.rbegin(); it != value.rend(); ++it)
            if (it->is_number_integer()) return it->get<int>();
    return 0;
}

// The last release of each format before kJavaFormat (these do not change any more).
struct Release {
    int         format;
    char const* version;
};
constexpr Release kOlder[] = {
    {1, "1.8.9"},   {2, "1.10.2"},  {3, "1.12.2"},  {4, "1.14.4"},  {5, "1.16.1"},  {6, "1.16.5"},  {7, "1.17.1"},
    {8, "1.18.2"},  {9, "1.19.2"},  {12, "1.19.3"}, {13, "1.19.4"}, {15, "1.20.1"}, {18, "1.20.2"}, {22, "1.20.4"},
    {32, "1.20.6"}, {34, "1.21.1"}, {42, "1.21.3"}, {46, "1.21.4"}, {55, "1.21.5"}, {63, "1.21.6"}, {64, "1.21.8"},
    {69, "1.21.10"},
};
} // namespace

int packFormat(Json const& doc) {
    if (!doc.is_object() || !doc.contains("pack") || !doc["pack"].is_object()) return 0;
    auto const& pack = doc["pack"];
    // 资源包的可选 supported_formats/max_format 是兼容范围；选档取它能支持的最高 Java
    // 版本。像 Cube Conception 这类旧 pack_format=15、supported_formats=[1,9999] 的包
    // 实际包含 1.21.4+ 方块，按 15 选成 1.20.1 会让 CTM connectBlocks 找不到 pale_oak。
    if (pack.contains("max_format")) if (int f = major(pack["max_format"]); f > 0) return f;
    if (pack.contains("supported_formats")) {
        auto const& range = pack["supported_formats"];
        if (range.is_object()) {
            for (auto key : {"max_inclusive", "max_format"})
                if (range.contains(key)) if (int f = major(range[key]); f > 0) return f;
        } else if (int f = lastInteger(range); f > 0) {
            return f;
        }
    }
    for (auto key : {"pack_format", "min_format"})
        if (pack.contains(key)) if (int f = major(pack[key]); f > 0) return f;
    if (pack.contains("supported_formats") && pack["supported_formats"].is_object()
        && pack["supported_formats"].contains("min_inclusive"))
        return major(pack["supported_formats"]["min_inclusive"]);
    return 0;
}

std::string olderVersion(Json const& mcmeta) {
    int const format = packFormat(mcmeta);
    if (format <= 0 || format >= kJavaFormat) return {};
    char const* version = kOlder[0].version;
    for (auto const& r : kOlder)
        if (r.format <= format) version = r.version;
    return version;
}
} // namespace tessera::java
