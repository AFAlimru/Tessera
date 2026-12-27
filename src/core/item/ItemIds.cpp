#include "core/item/ItemIds.h"

#include <charconv>
#include <map>
#include <string_view>
#include <unordered_map>

namespace tessera::itemids {
namespace {

struct Row {
    char const* java;
    char const* bedrock;
};
constexpr Row kRows[] = {
#include "core/item/ItemIds.inc"
};

// Java's own renames since 1.13, for packs that still have the old name.
std::map<std::string, std::string, std::less<>> const& renamedInJava() {
    static std::map<std::string, std::string, std::less<>> const m = {
        {"cactus_green", "green_dye"}, {"chain", "iron_chain"}, {"dandelion_yellow", "yellow_dye"}, {"grass", "short_grass"},
        {"grass_path", "dirt_path"}, {"pottery_shard_archer", "archer_pottery_sherd"},
        {"pottery_shard_arms_up", "arms_up_pottery_sherd"}, {"pottery_shard_prize", "prize_pottery_sherd"},
        {"pottery_shard_skull", "skull_pottery_sherd"}, {"rose_red", "red_dye"}, {"scute", "turtle_scute"}, {"sign", "oak_sign"},
        {"zombie_pigman_spawn_egg", "zombified_piglin_spawn_egg"},
    };
    return m;
}

struct Tables {
    std::unordered_map<std::string, std::vector<Bedrock>>                     fromJava;
    std::unordered_map<std::string, std::vector<std::pair<int, std::string>>> toJava; // aux (-1: any) -> Java id
    std::vector<std::string_view>                                             only; // Java has none ("*": anything)
};

int number(std::string_view s) {
    int v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

Tables load() {
    Tables t;
    for (auto const& row : kRows) {
        std::string const java = row.java;
        bool const        only = java == "only";
        if (!only) t.fromJava[java];
        std::string_view rest = row.bedrock;
        while (!rest.empty()) {
            auto const       space = rest.find(' ');
            std::string_view word  = rest.substr(0, space);
            rest                   = space == std::string_view::npos ? std::string_view{} : rest.substr(space + 1);
            if (only) {
                t.only.push_back(word);
                continue;
            }
            // "id", "id:3" or "id:1-47"
            auto const        colon = word.find(':');
            std::string const id{word.substr(0, colon)};
            int               lo = -1, hi = -1;
            if (colon != std::string_view::npos) {
                word            = word.substr(colon + 1);
                auto const dash = word.find('-');
                lo              = number(word.substr(0, dash));
                hi              = dash == std::string_view::npos ? lo : number(word.substr(dash + 1));
            }
            for (int aux = lo; aux <= hi; ++aux) {
                t.fromJava[java].push_back({id, aux});
                t.toJava[id].emplace_back(aux, java);
            }
        }
    }
    return t;
}

Tables const& tables() {
    static Tables const t = load();
    return t;
}

bool fits(std::string_view pattern, std::string_view id) {
    if (pattern.starts_with('*')) return id.ends_with(pattern.substr(1));
    if (pattern.ends_with('*')) return id.starts_with(pattern.substr(0, pattern.size() - 1));
    return id == pattern;
}

std::string stripNs(std::string s) {
    if (s.starts_with("minecraft:")) s = s.substr(10);
    return s;
}

} // namespace

std::vector<Bedrock> fromJava(std::string const& javaId) {
    std::string id = stripNs(javaId);
    if (auto it = renamedInJava().find(id); it != renamedInJava().end()) id = it->second;
    auto const& t = tables();
    if (auto it = t.fromJava.find(id); it != t.fromJava.end()) return it->second;
    return {Bedrock{id, -1}};
}

std::optional<std::string> toJava(std::string const& bedrockId, int aux) {
    std::string id = stripNs(bedrockId);
    if (id.starts_with("item.")) id = id.substr(5); // an item whose block has the plain name (item.campfire)
    if (id.empty() || id.find(':') != std::string::npos) return std::nullopt;
    auto const& t = tables();
    if (auto it = t.toJava.find(id); it != t.toJava.end()) {
        std::string const* any = nullptr;
        for (auto const& [value, java] : it->second) {
            if (value == aux && aux >= 0) return java;
            if (value < 0) any = &java;
        }
        if (any) return *any;
        return std::nullopt;
    }
    for (auto const& pattern : t.only)
        if (fits(pattern, id)) return std::nullopt;
    return id;
}

} // namespace tessera::itemids
