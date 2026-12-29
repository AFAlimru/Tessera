// Java 源态枚举与目标转换全部来自外部 StructGen::ReleaseBlockMap；不在 Tessera 内保存方块映射表。
#include "core/java/Profiles.h"
#include "structures/ReleaseBlockMap.h"

#include <algorithm>
#include <set>
#include <cstddef>
#include <format>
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

// Bedrock's on/off states. The index writes them 0/1; rules and the baker say true/false.
bool onOff(std::string_view key) {
    static std::set<std::string_view> const named = {
        "active", "big_dripleaf_head", "bloom", "can_summon", "crafting", "drag_down", "extinguished", "hanging", "lit",
        "minecraft:connection_down", "minecraft:connection_east", "minecraft:connection_north", "minecraft:connection_south",
        "minecraft:connection_up", "minecraft:connection_west", "natural", "ominous", "stability_check", "tip", "waterlogged"};
    return key.ends_with("_bit") || named.contains(key);
}

std::string spelled(std::string_view states) {
    std::string out;
    while (!states.empty()) {
        auto const comma = states.find(',');
        auto const one   = states.substr(0, comma);
        states           = comma == std::string_view::npos ? std::string_view{} : states.substr(comma + 1);
        auto const eq    = one.find('=');
        if (!out.empty()) out += ',';
        if (eq != std::string_view::npos && onOff(one.substr(0, eq)) && (one.substr(eq + 1) == "0" || one.substr(eq + 1) == "1"))
            out.append(one.substr(0, eq + 1)).append(one.back() == '1' ? "true" : "false");
        else out += one;
    }
    return out;
}

// Blocks StructGen leaves out because structures must not place them; packs draw these.
void addTechnical(MappingTable& table, int dataVersion) {
    auto const row = [&](std::string const& block, std::string const& props, std::string states) {
        table[block].try_emplace(props, BedrockState{dataVersion, block, std::move(states)});
    };
    // Java's orientation is the front and then the top; Bedrock turns the top away from north.
    constexpr char const* fronts[] = {"down", "up", "north", "south", "west", "east"}; // as facing_direction
    for (int f = 0; f < 6; ++f) {
        if (f >= 2) {
            row("jigsaw", std::string("orientation=") + fronts[f] + "_up", std::format("facing_direction={},rotation=0", f));
            continue;
        }
        constexpr char const* downTops[] = {"north", "west", "south", "east"}; // by rotation
        constexpr char const* upTops[]   = {"north", "east", "south", "west"};
        for (int r = 0; r < 4; ++r)
            row("jigsaw", std::format("orientation={}_{}", fronts[f], (f ? upTops : downTops)[r]), std::format("facing_direction={},rotation={}", f, r));
    }
    for (std::string const mode : {"save", "load", "corner", "data"}) row("structure_block", "mode=" + mode, "structure_block_type=" + mode);
    row("structure_void", "", "");
}

// Adds a version's rows; what the table has already stays.
void add(MappingTable& table, sg::ReleaseBlockMap const& map, int dataVersion) {
    struct Into {
        MappingTable& table;
        int           dataVersion;
    } into{table, dataVersion};
    map.forEachRow(
        [](void* context, sg::ReleaseRowView const& view) {
            auto&       to  = *static_cast<Into*>(context);
            auto const& row = view.translation;
            if (row.status != sg::ReleaseStatus::Candidate && row.status != sg::ReleaseStatus::Rail) return;
            std::string name, props;
            if (!sourceKey(view.key, name, props)) return;
            BedrockState out;
            out.dataVersion = to.dataVersion;
            if (!targetState(row.primary, out)) return;
            out.states = spelled(out.states);
            to.table[std::move(name)].try_emplace(std::move(props), std::move(out));
        },
        &into);
}
} // namespace

std::shared_ptr<MappingTable const> build(Input const& input) {
    std::string error;
    auto const  map = sg::ReleaseBlockMap::open(input.directory, input.java, input.target, error);
    if (!map) throw std::runtime_error(error);
    auto table = std::make_shared<MappingTable>();
    add(*table, *map, input.dataVersion);
    if (table->empty()) throw std::runtime_error("SG ReleaseBlockMap 未生成任何有效方块映射");
    addTechnical(*table, input.dataVersion);
    for (auto const& other : input.others)
        if (auto const more = sg::ReleaseBlockMap::open(input.directory, other.java, input.target, error))
            add(*table, *more, other.dataVersion < input.dataVersion ? other.dataVersion : 0); // the version asked for stays the newest
    return table;
}
} // namespace tessera::java::profiles
