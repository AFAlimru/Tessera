// BlockMap 实现：读 packs/structures/blockmap.json（名字）+ state_families.json（状态族），
// 做 Java 名+状态 → Bedrock 名+状态。规则顺序固定（与 tools/blockmap_rules.py 逐条一致）：
//   名字（含半砖 type=double 换名）→ 族规则（match 后缀）→ 老版单方块 states 规则 → 全局键映射 → 按键排序输出。
#include "structures/BlockMap.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <utility>

namespace rupina::structures {
namespace {

using Json = nlohmann::json;

bool containsString(std::vector<std::string> const& list, std::string const& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

std::vector<std::string> toStringArray(Json const& node) {
    std::vector<std::string> out;
    if (!node.is_array()) return out;
    for (auto const& item : node) {
        if (item.is_string()) out.push_back(item.get<std::string>());
    }
    return out;
}

std::map<std::string, std::string> toStringMap(Json const& node) {
    std::map<std::string, std::string> out;
    if (!node.is_object()) return out;
    for (auto const& item : node.items()) {
        if (item.value().is_string()) out.emplace(item.key(), item.value().get<std::string>());
        else if (item.value().is_boolean()) out.emplace(item.key(), item.value().get<bool>() ? "1" : "0");
        else if (item.value().is_number()) out.emplace(item.key(), std::to_string(item.value().get<long long>()));
    }
    return out;
}

// 状态值的类型归一：bool → "1"/"0"，int → 十进制，其余原样（BDS 的 BlockStateValueType 是 variant）。
std::string typedValue(BlockMap::StateRule const& rule, std::string const& value) {
    if (rule.type == "bool") {
        return (value == "1" || value == "true") ? "1" : "0";
    }
    if (rule.type == "int") {
        try {
            return std::to_string(std::stoll(value));
        } catch (std::exception const&) {
            return value;
        }
    }
    return value;
}

bool parseStateRule(Json const& node, BlockMap::StateRule& rule) {
    if (!node.is_object()) return false;
    rule.drop = node.value("drop", false);
    rule.to = node.value("to", std::string{});
    rule.type = node.value("type", std::string{});
    rule.map = toStringMap(node.value("map", Json::object()));
    return true;
}

void parseRule(Json const& node, BlockMap::Rule& rule) {
    rule.drop = toStringArray(node.value("drop", Json::array()));
    rule.add = toStringMap(node.value("add", Json::object()));
    if (node.contains("rename") && node["rename"].is_object()) {
        for (auto const& item : node["rename"].items()) {
            if (!item.value().is_array() || item.value().size() < 2) continue;
            std::pair<std::string, std::map<std::string, std::string>> entry;
            entry.first = item.value().at(0).get<std::string>();
            entry.second = toStringMap(item.value().at(1));
            rule.rename.emplace(item.key(), std::move(entry));
        }
    }
    if (node.contains("when") && node["when"].is_array()) {
        for (auto const& cond : node["when"]) {
            BlockMap::Rule::When when;
            when.key = cond.value("key", std::string{});
            when.is = cond.value("is", std::string{});
            when.set = toStringMap(cond.value("set", Json::object()));
            if (!when.key.empty() && !when.set.empty()) rule.when.push_back(std::move(when));
        }
    }
}

void sortStates(std::vector<BlockState>& states) {
    std::sort(states.begin(), states.end(), [](BlockState const& a, BlockState const& b) { return a.key < b.key; });
}

std::string_view shortName(std::string const& name) {
    size_t const colon = name.find(':');
    return colon == std::string::npos ? std::string_view(name) : std::string_view(name).substr(colon + 1);
}

bool endsWith(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

bool endsWith(std::string const& text, std::string_view suffix) { return endsWith(std::string_view(text), suffix); }

} // namespace

bool parseStateString(std::string_view text, std::string& name, std::vector<BlockState>& states) {
    states.clear();
    size_t const open = text.find('[');
    if (open == std::string_view::npos) {
        name.assign(text);
        return !name.empty();
    }
    if (text.back() != ']' || open == 0) return false;
    name.assign(text.substr(0, open));
    std::string_view const body = text.substr(open + 1, text.size() - open - 2);
    size_t start = 0;
    while (start < body.size()) {
        size_t const comma = body.find(',', start);
        std::string_view const pair = body.substr(start, comma == std::string_view::npos ? std::string_view::npos
                                                                                        : comma - start);
        size_t const equal = pair.find('=');
        if (equal == std::string_view::npos) return false;
        states.push_back(BlockState{std::string(pair.substr(0, equal)), std::string(pair.substr(equal + 1))});
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return true;
}

std::string renderStateString(std::string_view name, std::span<BlockState const> states) {
    std::string out(name);
    if (states.empty()) return out;
    out += '[';
    for (size_t i = 0; i < states.size(); ++i) {
        if (i != 0) out += ',';
        out += states[i].key;
        out += '=';
        out += states[i].value;
    }
    out += ']';
    return out;
}

bool BlockMap::load(std::filesystem::path const& path, std::string& message) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        message = "打不开映射表：" + path.generic_string();
        return false;
    }
    try {
        Json const doc = Json::parse(stream);
        if (!doc.contains("version") || doc["version"].get<int>() != 1) {
            message = "映射表版本不支持（期望 1）：" + path.generic_string();
            return false;
        }
        mNames.clear();
        mRules.clear();
        Json const& names = doc.at("nameMap");
        for (auto const& item : names.items()) {
            Json const& value = item.value();
            if (value.is_array() && !value.empty() && value.at(0).is_string()) {
                mNames.emplace(item.key(), value.at(0).get<std::string>());
            } else if (value.is_string()) {
                mNames.emplace(item.key(), value.get<std::string>());
            }
        }
        if (doc.contains("states") && doc["states"].is_object()) {
            for (auto const& item : doc["states"].items()) {
                Rule rule;
                parseRule(item.value(), rule);
                mRules.emplace(item.key(), std::move(rule));
            }
        }
        mFilter = toStringArray(doc.value("filter", Json::array()));
        mDrop = toStringArray(doc.value("drop", Json::array()));
        mConnectors = toStringArray(doc.value("connectors", Json::array()));
        mFallback = doc.value("fallback", std::string("minecraft:stone"));
        if (mNames.empty()) {
            message = "映射表里没有任何方块名：" + path.generic_string();
            return false;
        }
        mLoaded = true;
    } catch (std::exception const& error) {
        // 只允许在加载边界收异常（§7.4）：转成"降级"而不是崩
        message = "映射表 JSON 解析失败：" + path.generic_string() + "：" + error.what();
        return false;
    }
    // 状态族表与 blockmap 同目录；缺它不阻断名字映射（老 pack 仍可用），但族规则为空。
    std::filesystem::path const families = path.parent_path() / kFamiliesFile;
    std::string ignored;
    (void)loadFamilies(families, ignored);
    return true;
}

bool BlockMap::loadFamilies(std::filesystem::path const& path, std::string& message) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        message = "打不开状态族表：" + path.generic_string();
        return false;
    }
    try {
        Json const doc = Json::parse(stream);
        mFamilies.clear();
        mGlobal.clear();
        mDoubleNames.clear();
        for (auto const& item : doc.at("families").items()) {
            Family family;
            family.name = item.key();
            family.match = toStringArray(item.value().value("match", Json::array()));
            family.add = toStringMap(item.value().value("add", Json::object()));
            if (item.value().contains("java") && item.value()["java"].is_object()) {
                for (auto const& rule : item.value()["java"].items()) {
                    StateRule parsed;
                    if (parseStateRule(rule.value(), parsed)) family.java.emplace(rule.key(), std::move(parsed));
                }
            }
            if (!family.match.empty()) mFamilies.push_back(std::move(family));
        }
        if (doc.contains("global") && doc["global"].is_object()) {
            for (auto const& item : doc["global"].items()) {
                StateRule rule;
                if (parseStateRule(item.value(), rule)) mGlobal.emplace(item.key(), std::move(rule));
            }
        }
        if (doc.contains("nameOverrides") && doc["nameOverrides"].is_object()) {
            for (auto const& item : doc["nameOverrides"].items()) {
                if (item.value().is_object() && item.value().contains("name")) {
                    mDoubleNames.emplace(item.key(), item.value()["name"].get<std::string>());
                }
            }
        }
        return true;
    } catch (std::exception const& error) {
        message = "状态族表 JSON 解析失败：" + path.generic_string() + "：" + error.what();
        return false;
    }
}

BlockMap::Family const* BlockMap::familyOf(std::string const& name) const {
    std::string_view const shortNameValue = shortName(name);
    for (Family const& family : mFamilies) {
        for (std::string const& pattern : family.match) {
            if (!pattern.empty() && pattern.front() == '*' && endsWith(shortNameValue, pattern.substr(1))) return &family;
            if (!pattern.empty() && pattern.back() == '*' && shortNameValue.rfind(pattern.substr(0, pattern.size() - 1), 0) == 0)
                return &family;
            if (shortNameValue == pattern) return &family;
        }
    }
    return nullptr;
}

std::string BlockMap::doubleName(std::string const& name) const {
    auto const override = mDoubleNames.find(name);
    if (override != mDoubleNames.end()) return override->second;
    std::string out = name;
    size_t const copper = out.find("cut_copper_slab");
    if (copper != std::string::npos) {
        out.replace(copper, std::string("cut_copper_slab").size(), "double_cut_copper_slab");
        return out;
    }
    if (endsWith(out, "_slab")) {
        out.replace(out.size() - 5, 5, "_double_slab");
    }
    return out;
}

void BlockMap::applyGlobal(std::string const& key, std::string const& value, std::map<std::string, std::string>& out,
                           std::vector<std::string>& dropped) const {
    auto const rule = mGlobal.find(key);
    if (rule == mGlobal.end() || rule->second.drop) {
        dropped.push_back(key);
        return;
    }
    std::string const target = rule->second.to.empty() ? key : rule->second.to;
    // global 规则也支持值映射（与族规则同一语义）：没列在 map 里的值 = 不是我们认得的语义 → 丢键。
    if (!rule->second.map.empty()) {
        auto const mapped = rule->second.map.find(value);
        if (mapped == rule->second.map.end()) {
            dropped.push_back(key);
            return;
        }
        out[target] = mapped->second;
        return;
    }
    out[target] = typedValue(rule->second, value);
}

void BlockMap::mapWithFamily(Family const& family, std::span<BlockState const> states, BlockMapResult& out) const {
    std::map<std::string, std::string> merged;
    for (auto const& [key, value] : family.add) merged[key] = value;
    for (BlockState const& state : states) {
        auto const rule = family.java.find(state.key);
        if (rule == family.java.end()) {
            applyGlobal(state.key, state.value, merged, out.droppedKeys);
            continue;
        }
        if (rule->second.drop) {
            out.droppedKeys.push_back(state.key);
            continue;
        }
        std::string const target = rule->second.to.empty() ? state.key : rule->second.to;
        if (rule->second.map.empty()) {
            merged[target] = typedValue(rule->second, state.value);
            continue;
        }
        auto const mapped = rule->second.map.find(state.value);
        if (mapped == rule->second.map.end()) {
            out.droppedKeys.push_back(state.key);
            continue;
        }
        merged[target] = mapped->second;
    }
    for (auto const& [key, value] : merged) out.states.push_back(BlockState{key, value});
}

void BlockMap::mapWithRule(Rule const& rule, std::span<BlockState const> states, BlockMapResult& out) const {
    std::map<std::string, std::string> merged;
    for (auto const& [key, value] : rule.add) merged[key] = value;
    std::map<std::string, std::string> derived;
    for (Rule::When const& condition : rule.when) {
        for (BlockState const& state : states) {
            if (state.key != condition.key || state.value != condition.is) continue;
            for (auto const& [key, value] : condition.set) derived[key] = value;
        }
    }
    for (BlockState const& state : states) {
        auto const renamed = rule.rename.find(state.key);
        if (renamed == rule.rename.end()) {
            merged[state.key] = state.value;
            continue;
        }
        auto const mapped = renamed->second.second.find(state.value);
        if (mapped == renamed->second.second.end()) {
            out.droppedKeys.push_back(state.key);
            continue;
        }
        merged[renamed->second.first] = mapped->second;
    }
    for (auto const& [key, value] : derived) merged[key] = value;
    for (std::string const& key : rule.drop) {
        if (merged.erase(key) != 0) out.droppedKeys.push_back(key);
    }
    for (auto const& [key, value] : merged) out.states.push_back(BlockState{key, value});
}

BlockMapResult BlockMap::map(std::string_view javaName, std::span<BlockState const> states) const {
    BlockMapResult result;
    std::string const name(javaName);
    if (containsString(mDrop, name)) {
        result.kind = BlockKind::Dropped;
        return result;
    }
    if (containsString(mFilter, name)) {
        result.kind = BlockKind::Filtered;
        return result;
    }
    if (containsString(mConnectors, name)) {
        result.kind = BlockKind::Filtered;   // jigsaw：方块不写，连接器另走 NbtTemplate::connectors
        return result;
    }
    auto const named = mNames.find(name);
    if (named == mNames.end()) {
        result.kind = BlockKind::Unmapped;
        return result;
    }
    result.kind = BlockKind::Mapped;
    result.name = named->second;
    // 半砖 type=double：Bedrock 是独立方块，名字随状态变（oak_slab[type=double] → oak_double_slab）
    bool isDouble = false;
    for (BlockState const& state : states) {
        if (state.key == "type" && state.value == "double") isDouble = true;
    }
    if (isDouble && (mDoubleNames.count(name) != 0 || endsWith(name, "_slab"))) {
        result.name = doubleName(name);
        for (BlockState const& state : states) result.droppedKeys.push_back(state.key);
        return result;
    }
    if (Family const* family = familyOf(name)) {
        mapWithFamily(*family, states, result);
    } else {
        auto const found = mRules.find(name);
        if (found != mRules.end()) {
            mapWithRule(found->second, states, result);
        } else {
            for (BlockState const& state : states) {
                std::map<std::string, std::string> out;
                applyGlobal(state.key, state.value, out, result.droppedKeys);
                for (auto const& [key, value] : out) result.states.push_back(BlockState{key, value});
            }
        }
    }
    sortStates(result.states);

    // 附加层：Java waterlogged / 隐含水层方块在基岩是「主层方块 + 第二层水」。
    // 目标与 StructGen tools/blockmap 的 WATER 规则一致（docs/MAPPING.md 的 targetLayersObserved）。
    bool waterlogged = false;
    for (BlockState const& state : states) {
        if (state.key == "waterlogged" && state.value == "true") waterlogged = true;
    }
    bool const aquatic = name == "minecraft:kelp" || name == "minecraft:kelp_plant"
                      || name == "minecraft:seagrass" || name == "minecraft:tall_seagrass"
                      || name == "minecraft:bubble_column";
    if (waterlogged || aquatic) {
        result.extra = BlockMapExtra{"minecraft:water", {BlockState{"liquid_depth", "0"}}};
    }
    return result;
}

BlockMapResult BlockMap::mapStateString(std::string_view javaState) const {
    std::string name;
    std::vector<BlockState> states;
    if (!parseStateString(javaState, name, states)) {
        BlockMapResult failed;
        failed.kind = BlockKind::Unmapped;
        return failed;
    }
    return map(name, states);
}

} // namespace rupina::structures
