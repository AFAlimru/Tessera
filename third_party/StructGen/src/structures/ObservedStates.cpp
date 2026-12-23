// 实测门实现：读映射表数据根的 bedrock_states.json，按 observed 过滤状态。
// 判定表与 tools/blockmap_rules.py 的 Rules._gate_reason 一一对应，改这里必须同步改那边
// （离线验证器 state_validate.py 会拿同一张表复核 .bin）。表根见 structures::blockmapDir()。
#include "structures/ObservedStates.h"

#include "structures/Log.h"
#include "structures/BlockmapPaths.h"
#include "structures/StructureTemplate.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <utility>

namespace rupina::structures {
namespace {

using Json = nlohmann::json;

constexpr char const kSwitchName[] = "RUPINA_STRUCT_STATES";
constexpr char const kSwitchOff[] = "off";

// JSON 的 observed 值统一成字符串（表里现在只有字符串；数字/布尔也照 BlockState 的写法归一）
std::string observedText(Json const& node) {
    if (node.is_string()) return node.get<std::string>();
    if (node.is_number_integer()) return std::to_string(node.get<long long>());
    if (node.is_boolean()) return node.get<bool>() ? "1" : "0";
    return std::string{};
}

bool readKeySpecs(Json const& states, ObservedStates::KeySpecs& out) {
    if (!states.is_object()) return false;
    for (auto const& item : states.items()) {
        if (!item.value().is_object()) continue;
        std::vector<std::string> observed;
        if (item.value().contains("observed") && item.value()["observed"].is_array()) {
            for (auto const& value : item.value()["observed"]) {
                std::string text = observedText(value);
                if (!text.empty()) observed.push_back(std::move(text));
            }
        }
        out.emplace(item.key(), std::move(observed));   // 空向量 = 该键没有实测值
    }
    return true;
}

// j2b 白名单格式：{"blocks": {"minecraft:x": {"key": ["值", ...]}}}（tools/nbt2pack.py 生成）
bool readAllowlist(Json const& blocks, std::map<std::string, ObservedStates::KeySpecs>& out) {
    if (!blocks.is_object()) return false;
    for (auto const& item : blocks.items()) {
        if (!item.value().is_object()) continue;
        ObservedStates::KeySpecs specs;
        for (auto const& pair : item.value().items()) {
            if (!pair.value().is_array()) continue;
            std::vector<std::string> values;
            for (auto const& value : pair.value()) {
                std::string text = observedText(value);
                if (!text.empty()) values.push_back(std::move(text));
            }
            specs.emplace(pair.key(), std::move(values));
        }
        out.emplace(item.key(), std::move(specs));
    }
    return true;
}

} // namespace

bool structureStatesDisabled() {
    // 环境变量是显式诊断开关（与 RUPINA_NO_HOOKS 同类），不是隐藏输入：进程内只读一次
    static bool const disabled = [] {
        char const* raw = std::getenv(kSwitchName);
        if (!raw) return false;
        std::string text(raw);
        for (char& ch : text) ch = static_cast<char>(::tolower(static_cast<unsigned char>(ch)));
        return text == kSwitchOff;
    }();
    return disabled;
}

bool ObservedStates::load(std::filesystem::path const& path, std::string& message) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        message = "打不开实测状态表：" + path.generic_string() + "（本进程不写任何方块状态）";
        return false;
    }
    try {
        Json const doc = Json::parse(stream);
        Json const& blocks = doc.at("blocks");
        if (!blocks.is_object()) {
            message = "实测状态表没有 blocks 对象：" + path.generic_string();
            return false;
        }
        mBlocks.clear();
        for (auto const& item : blocks.items()) {
            if (!item.value().is_object()) continue;
            KeySpecs specs;
            if (!readKeySpecs(item.value().value("states", Json::object()), specs)) continue;
            mBlocks.emplace(item.key(), std::move(specs));
        }
        mLoaded = !mBlocks.empty();
        if (!mLoaded) message = "实测状态表里没有任何方块：" + path.generic_string();
        return mLoaded;
    } catch (std::exception const& error) {
        // 只允许在加载边界收异常（§7.4）：转成"不写状态"降级，不崩
        message = "实测状态表 JSON 解析失败：" + path.generic_string() + "：" + error.what();
        return false;
    }
}

bool ObservedStates::loadJ2b(std::filesystem::path const& path, std::string& message) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        message = "打不开 j2b 白名单：" + path.generic_string() + "（只按 observed 核对）";
        return false;
    }
    try {
        Json const doc = Json::parse(stream);
        Json const& blocks = doc.at("blocks");
        std::map<std::string, KeySpecs> loaded;
        if (!readAllowlist(blocks, loaded)) {
            message = "j2b 白名单没有 blocks 对象：" + path.generic_string();
            return false;
        }
        mJ2b.swap(loaded);
        return !mJ2b.empty();
    } catch (std::exception const& error) {
        // 加载边界才收异常（§7.4）：白名单坏 = 退回"只认 observed"，不崩
        message = "j2b 白名单 JSON 解析失败：" + path.generic_string() + "：" + error.what();
        return false;
    }
}

size_t ObservedStates::gate(std::string const& bedrockName, std::vector<BlockState>& states,
                            std::vector<std::string>& droppedKeys) const {
    if (states.empty()) return 0;
    if (structureStatesDisabled()) {
        for (BlockState const& state : states) droppedKeys.push_back(state.key);
        size_t const count = states.size();
        states.clear();
        return count;   // 总开关：一个状态都不写
    }
    if (!mLoaded) {   // 实测表没加载 = 无法核对 → 一律不写（含 j2b 白名单：两张表必须成对生效）
        for (BlockState const& state : states) droppedKeys.push_back(state.key);
        size_t const count = states.size();
        states.clear();
        return count;
    }
    auto const block = mBlocks.find(bedrockName);
    auto const confirm = mJ2b.find(bedrockName);
    bool const hasModel = block != mBlocks.end() && !block->second.empty();
    if (!hasModel && confirm == mJ2b.end()) {
        for (BlockState const& state : states) droppedKeys.push_back(state.key);
        size_t const count = states.size();
        states.clear();   // 方块不在表里 / 没有状态模型 → 只写方块名
        return count;
    }
    size_t dropped = 0;
    std::vector<BlockState> kept;
    kept.reserve(states.size());
    for (BlockState const& state : states) {
        bool allowed = false;
        if (hasModel) {
            auto const spec = block->second.find(state.key);
            allowed = spec != block->second.end() &&
                      std::find(spec->second.begin(), spec->second.end(), state.value) != spec->second.end();
        }
        if (!allowed && confirm != mJ2b.end()) {
            auto const extra = confirm->second.find(state.key);
            allowed = extra != confirm->second.end() &&
                      std::find(extra->second.begin(), extra->second.end(), state.value) != extra->second.end();
        }
        if (allowed) {
            kept.push_back(state);
            continue;
        }
        droppedKeys.push_back(state.key);
        ++dropped;
    }
    states.swap(kept);
    return dropped;
}

ObservedStates const& structureObservedStates() {
    static ObservedStates const table = [] {
        ObservedStates loaded;
        std::string   message;
        std::filesystem::path const dir = blockmapDir();
        bool const haveDir = !dir.empty();
        if (!haveDir) message = "找不到映射表目录（mods/StructGen/data/blockmap / mods/Rupina/packs/structures）";
        bool const ok = haveDir && loaded.load(dir / ObservedStates::kFileName, message);
        std::string j2bMessage;
        bool const j2bOk = haveDir && loaded.loadJ2b(dir / ObservedStates::kJ2bFileName, j2bMessage);
        if (ok) {
            logInfo("[struct] 状态实测门就绪 | 方块 {} 个 | j2b 白名单 {} 个 | 表={}", loaded.blockCount(),
                    loaded.j2bBlockCount(), (dir / ObservedStates::kFileName).generic_string());
            if (!j2bOk) logInfo("[struct] j2b 白名单未生效 | {} → 只按 observed 核对", j2bMessage);
        } else {
            // 表不可读 = 无法核对实测 → 一律不写状态（宁可没状态，不可给错状态）
            logInfo("[struct] 状态实测门不可用 | {} → 结构与模板只写方块名，不写任何状态", message);
        }
        return loaded;
    }();
    return table;
}

} // namespace rupina::structures
