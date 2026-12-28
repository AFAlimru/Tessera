// Java 源态枚举与目标转换全部来自外部 StructGen::ReleaseBlockMap；不在 Tessera 内保存方块映射表。
#include "core/java/Profiles.h"
#include "structures/ReleaseBlockMap.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>

namespace tessera::java::profiles {
namespace {
namespace sg = rupina::structures;

bool sourceKey(std::string_view key, std::string& name, std::string& props) {
    constexpr std::string_view ns = "minecraft:";
    auto const                    open = key.find('[');
    auto const                    base = key.substr(0, open);
    if (!base.starts_with(ns)) return false;
    name = std::string(base.substr(ns.size()));
    if (name.empty() || name.find(':') != std::string::npos) return false;
    if (open == std::string_view::npos) {
        props.clear();
        return true;
    }
    if (key.back() != ']' || open + 1 >= key.size()) return false;
    props = std::string(key.substr(open + 1, key.size() - open - 2));
    return props.find('[') == std::string::npos && props.find(']') == std::string::npos;
}

bool targetState(std::string_view primary, BedrockState& out) {
    constexpr std::string_view ns = "minecraft:";
    if (!primary.starts_with(ns)) return false;
    primary.remove_prefix(ns.size());
    auto const open = primary.find('[');
    if (open == std::string_view::npos) {
        out.name = std::string(primary);
        out.states.clear();
        return !out.name.empty();
    }
    if (open == 0 || primary.back() != ']') return false;
    out.name   = std::string(primary.substr(0, open));
    out.states = std::string(primary.substr(open + 1, primary.size() - open - 2));
    return true;
}
} // namespace

std::shared_ptr<MappingTable const> build(Input const& input) {
    std::string error;
    auto const  map = sg::ReleaseBlockMap::open(input.directory, input.java, input.target, error);
    if (!map) throw std::runtime_error(error);
    auto table = std::make_shared<MappingTable>();
    for (std::size_t i = 0; i < map->size(); ++i) {
        auto const key = map->keyAt(i);
        auto const row = map->lookup(key);
        if (row.status != sg::ReleaseStatus::Candidate && row.status != sg::ReleaseStatus::Rail) continue;
        std::string name, props;
        if (!sourceKey(key, name, props)) continue;
        BedrockState out;
        out.dataVersion = input.dataVersion;
        if (!targetState(row.primary, out)) continue;
        (*table)[std::move(name)].emplace(std::move(props), std::move(out));
    }
    if (table->empty()) throw std::runtime_error("SG ReleaseBlockMap 未生成任何有效方块映射");
    return table;
}
} // namespace tessera::java::profiles
