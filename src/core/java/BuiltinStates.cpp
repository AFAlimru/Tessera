// Which vanilla Java model each block state and each item shows, for players without Java Edition:
// a pack that brings only a model or a texture relies on it. The rules are in BuiltinStates.inc and
// BuiltinItems.inc, written as tools/java_names/make_states.py and make_items.py explain; here they
// are turned back into blockstate files and item definitions.
#include "core/java/JavaPack.h"

#include <format>
#include <map>
#include <set>
#include <string_view>

namespace tessera::java {
namespace {

using View = std::string_view;

constexpr View kStates = "assets/minecraft/blockstates/";
constexpr View kItems  = "assets/minecraft/items/";
constexpr View kExt    = ".json";

struct Row {
    View rule, blocks;
};
constexpr Row kRows[] = {
#include "core/java/BuiltinStates.inc"
};
constexpr Row kItemRows[] = {
#include "core/java/BuiltinItems.inc"
};

std::vector<View> split(View text, char at) {
    std::vector<View> out;
    for (size_t from = 0;;) {
        size_t const to = text.find(at, from);
        out.push_back(text.substr(from, to == View::npos ? to : to - from));
        if (to == View::npos) return out;
        from = to + 1;
    }
}

struct Block {
    View rule, own, second; // "@" and "$" in the rule
};

std::map<View, Block> const& blocks() {
    static std::map<View, Block> const all = [] {
        std::map<View, Block> out;
        for (auto const& row : kRows)
            for (View entry : split(row.blocks, ' ')) {
                auto const names = split(entry, '=');
                out[names[0]]    = {row.rule, names.size() > 1 ? names[1] : names[0], names.size() > 2 ? names[2] : View()};
            }
        return out;
    }();
    return all;
}

std::string modelText(Block const& b, View name) {
    std::string out = "\"model\":\"block/";
    if (name.starts_with('@') || name.starts_with('$')) {
        out += name[0] == '@' ? b.own : b.second;
        name.remove_prefix(1);
    }
    return (out += name) += '"';
}

// "@_side y90 u/@": one model with its turn, or several to pick from.
std::string applyText(Block const& b, View text) {
    std::string out;
    auto const  picks = split(text, '/');
    for (View pick : picks) {
        auto const words = split(pick, ' ');
        out += (out.empty() ? "{" : ",{") + modelText(b, words[0]);
        for (size_t i = 1; i < words.size(); ++i) {
            View const w = words[i];
            if (w == "u") out += ",\"uvlock\":true";
            else out += std::format(",\"{}\":{}", w[0] == 'w' ? View("weight") : w.substr(0, 1), w.substr(1));
        }
        out += '}';
    }
    return picks.size() > 1 ? "[" + out + "]" : out;
}

std::string multipartText(Block const& b) {
    std::string out;
    for (View part : split(b.rule.substr(1), ';')) {
        size_t const colon = part.find(':');
        out += out.empty() ? "{" : ",{";
        if (View const when = part.substr(0, colon); !when.empty()) {
            std::string any;
            auto const  ways = split(when, '/');
            for (View way : ways) {
                any += any.empty() ? "{" : ",{";
                bool first = true;
                for (View c : split(way, '&')) {
                    size_t const eq = c.find('=');
                    any += std::format("{}\"{}\":\"{}\"", first ? "" : ",", c.substr(0, eq), c.substr(eq + 1));
                    first = false;
                }
                any += '}';
            }
            out += "\"when\":" + (ways.size() > 1 ? "{\"OR\":[" + any + "]}" : any) + ',';
        }
        out += "\"apply\":" + applyText(b, part.substr(colon + 1)) + '}';
    }
    return "{\"multipart\":[" + out + "]}";
}

std::string variantsText(Block const& b) {
    auto const parts = split(b.rule, '|');
    struct Property {
        View              name;
        std::vector<View> values;
        size_t            at = 0;
    };
    std::vector<Property> props;
    if (!parts[0].empty())
        for (View p : split(parts[0], ';')) {
            size_t const eq = p.find('=');
            props.push_back({p.substr(0, eq), split(p.substr(eq + 1), ',')});
        }
    struct Column {
        char                what;
        std::vector<size_t> needs; // the properties it hangs on
        std::vector<View>   values;
    };
    std::vector<Column> columns;
    for (size_t i = 1; i < parts.size(); ++i) {
        size_t const colon = parts[i].find(':');
        Column       c{parts[i][0], {}, split(parts[i].substr(colon + 1), ',')};
        if (colon > 2)
            for (View n : split(parts[i].substr(2, colon - 2), ' '))
                for (size_t k = 0; k < props.size(); ++k)
                    if (props[k].name == n) c.needs.push_back(k);
        columns.push_back(std::move(c));
    }
    std::string out;
    for (;;) { // every combination of the properties' values
        std::string key;
        for (auto const& p : props) key += std::format("{}{}={}", key.empty() ? "" : ",", p.name, p.values[p.at]);
        std::string look;
        bool        whole = false;
        for (auto const& c : columns) {
            size_t at = 0;
            for (size_t k : c.needs) at = at * props[k].values.size() + props[k].at;
            View const v = c.values[at];
            if (c.what == 'a') look = applyText(b, v), whole = true;
            else if (c.what == 'm') look += modelText(b, v);
            else if (v != "0") look += c.what == 'u' ? std::string(",\"uvlock\":true") : std::format(",\"{}\":{}", c.what, v);
        }
        out += std::format("{}\"{}\":{}", out.empty() ? "" : ",", key, whole ? look : "{" + look + "}");
        size_t k = props.size();
        while (k > 0 && ++props[k - 1].at == props[k - 1].values.size()) props[--k].at = 0;
        if (k == 0) break;
    }
    return "{\"variants\":{" + out + "}}";
}

std::map<View, View> const& items() { // -> its rule
    static std::map<View, View> const all = [] {
        std::map<View, View> out;
        for (auto const& row : kItemRows)
            for (View item : split(row.blocks, ' ')) out[item] = row.rule;
        return out;
    }();
    return all;
}

// "block/@ constant:48b518": a model with its tints; "!": an item the game draws by code.
std::string itemModelText(View item, View text) {
    if (text == "!") return R"({"type":"special"})";
    auto const  words = split(text, ' ');
    std::string model(words[0]);
    if (size_t const at = model.find('@'); at != std::string::npos) model.replace(at, 1, item);
    std::string tints;
    for (size_t i = 1; i < words.size(); ++i) {
        auto const t = split(words[i], ':');
        tints += std::format("{}{{\"type\":\"{}\"", i > 1 ? "," : "", t[0]);
        if (t.size() > 1)
            tints += std::format(",\"{}\":{}", t[0] == "constant" ? "value" : "default", std::strtoul(std::string(t[1]).c_str(), nullptr, 16));
        tints += '}';
    }
    return std::format(R"({{"type":"model","model":"{}"{}}})", model, tints.empty() ? "" : ",\"tints\":[" + tints + "]");
}

// Items whose pictures hang on more than a rule can say.
std::string liveItemText(View item) {
    // 32 needles, 64 hours; the first and the last half step show the same one.
    bool const  clock = item == "clock";
    int const   n = clock ? 64 : 32, first = clock ? 0 : 16;
    std::string entries;
    for (int k = 0; k <= n; ++k)
        entries += std::format(R"({}{{"threshold":{},"model":{{"type":"model","model":"item/{}_{:02}"}}}})", k ? "," : "",
                               k ? k - 0.5 : 0.0, item, (k + first) % n);
    return std::format(R"({{"model":{{"type":"range_dispatch","property":"{}","scale":{},"entries":[{}]}}}})", clock ? "time" : "compass", n,
                       entries);
}
bool wornArmour(View item) { // what can have a trim
    if (item == "leather_horse_armor") return false;
    for (View part : {View("_helmet"), View("_chestplate"), View("_leggings"), View("_boots")})
        if (item.ends_with(part)) return true;
    return false;
}

// A bow or crossbow: at rest, and drawn in three steps.
std::string drawnText(View item, View property, View scale, View second, View third) {
    return std::format(R"({{"type":"condition","property":"using_item","on_false":{{"type":"model","model":"item/{0}"}},)"
                       R"("on_true":{{"type":"range_dispatch","property":"{1}","scale":{2},"entries":[)"
                       R"({{"threshold":{3},"model":{{"type":"model","model":"item/{0}_pulling_1"}}}},)"
                       R"({{"threshold":{4},"model":{{"type":"model","model":"item/{0}_pulling_2"}}}}],)"
                       R"("fallback":{{"type":"model","model":"item/{0}_pulling_0"}}}}}})", item, property, scale, second, third);
}

std::string itemText(View item, View rule) {
    for (View prefix : {View("waxed_"), View("infested_")})
        if (item.starts_with(prefix)) item.remove_prefix(prefix.size());
    if (item == "compass" || item == "recovery_compass" || item == "clock") return liveItemText(item);
    if (item == "crossbow")
        return R"({"model":{"type":"select","property":"charge_type","cases":[)"
               R"({"when":"arrow","model":{"type":"model","model":"item/crossbow_arrow"}},)"
               R"({"when":"rocket","model":{"type":"model","model":"item/crossbow_firework"}}],)"
               R"("fallback":)" + drawnText("crossbow", "crossbow/pull", "1", "0.58", "1") + "}}";
    if (item == "bow") return "{\"model\":" + drawnText("bow", "use_duration", "0.05", "0.65", "0.9") + "}";
    if (item == "fishing_rod")
        return R"({"model":{"type":"condition","property":"fishing_rod/cast",)"
               R"("on_true":{"type":"model","model":"item/fishing_rod_cast"},"on_false":{"type":"model","model":"item/fishing_rod"}}})";
    if (item == "wolf_armor")
        return R"({"model":{"type":"condition","property":"has_component","component":"dyed_color",)"
               R"("on_true":{"type":"model","model":"item/wolf_armor_dyed","tints":[{"type":"constant","value":16777215},{"type":"dye","default":0}]},)"
               R"("on_false":{"type":"model","model":"item/wolf_armor"}}})";
    if (wornArmour(item) && rule.find('?') == View::npos)
        return R"({"model":{"type":"select","property":"trim_material","cases":[],"fallback":)" + itemModelText(item, rule) + "}}";
    size_t const ask = rule.find('?');
    if (ask == View::npos) return "{\"model\":" + itemModelText(item, rule) + "}";
    size_t const      bar   = rule.find('|', ask);
    View const        what  = rule.substr(0, ask);
    std::string const yes   = itemModelText(item, rule.substr(ask + 1, bar - ask - 1));
    std::string const no    = itemModelText(item, rule.substr(bar + 1));
    size_t const      equal = what.find('=');
    if (equal == View::npos)
        return std::format(R"({{"model":{{"type":"condition","property":"{}","on_true":{},"on_false":{}}}}})", what, yes, no);
    std::string when;
    for (View v : split(what.substr(equal + 1), ',')) when += std::format("{}\"{}\"", when.empty() ? "" : ",", v);
    return std::format(R"({{"model":{{"type":"select","property":"{}","cases":[{{"when":[{}],"model":{}}}],"fallback":{}}}}})",
                       what.substr(0, equal), when, yes, no);
}

class BuiltinAssets final : public Assets {
public:
    std::optional<std::string> read(std::string const& path) const override {
        View name = path;
        if (!name.ends_with(kExt)) return std::nullopt;
        name.remove_suffix(kExt.size());
        if (name.starts_with(kItems)) {
            name.remove_prefix(kItems.size());
            auto const it = items().find(name);
            return it == items().end() ? std::nullopt : std::optional(itemText(name, it->second));
        }
        if (!name.starts_with(kStates)) return std::nullopt;
        name.remove_prefix(kStates.size());
        auto const it = blocks().find(name);
        if (it == blocks().end()) return std::nullopt;
        return it->second.rule.starts_with('*') ? multipartText(it->second) : variantsText(it->second);
    }
    std::vector<std::string> list(std::string const& prefix) const override {
        std::vector<std::string> out;
        auto add = [&](View dir, View name) {
            if (std::string path = std::format("{}{}{}", dir, name, kExt); path.starts_with(prefix)) out.push_back(std::move(path));
        };
        for (auto const& [name, _] : blocks()) add(kStates, name);
        for (auto const& [name, _] : items()) add(kItems, name);
        return out;
    }
};

BuiltinAssets const kBuiltin;

} // namespace

std::optional<std::string> readVanilla(Assets const* jar, std::string const& path) {
    if (jar)
        if (auto text = jar->read(path)) return text;
    return kBuiltin.read(path);
}

std::vector<std::string> listVanilla(Assets const* jar, std::string const& prefix) {
    auto const            own = kBuiltin.list(prefix);
    std::set<std::string> all(own.begin(), own.end());
    if (jar)
        for (auto& path : jar->list(prefix)) all.insert(std::move(path));
    return {all.begin(), all.end()};
}

} // namespace tessera::java
