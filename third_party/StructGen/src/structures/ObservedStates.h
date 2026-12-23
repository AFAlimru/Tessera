// 方块状态实测门（唯一出口）：只允许写出 BDS 真的写进世界库见过的状态值。
//
// 为什么要有这个东西：`state_families.json` 的 schema.domain 是从 Java 词表外推的"可能值域"，
// 2026-11-23 之前被当成了"实测值域"用了出去 —— 客户端进服直接报错（关键词 Ladder），因为
// `ladder` 的 facing_direction 我们只知道 0，却按 Java 的 facing 写 2/3/4/5。
// 判据快照：`packs/structures/bedrock_states.json` 的 blocks[name].states[key].observed。
//
// 规则（与 tools/blockmap_rules.py 的 Rules.gate_states 逐条一致）：
//   值 ∈ observed                       → 输出
//   值 ∈ j2b 白名单（第二证据源，D46）    → 输出（转换期已按"键∈模型 ∧ 值∈domain"核对过）
//   值 ∈ domain 但两边都没有            → 丢该键
//   键不在实测表里                      → 丢该键
//   方块在表里但 states 为空            → 丢该方块全部键（只写方块名）
//   方块不在表里（含整表没加载）        → 丢该方块全部键（键无从核对 = 未实测）
// 丢键不崩（客户端用默认值），给错值会崩 —— 所以这个门只会"少写"，永远不会"多写"。
//
// 总开关：环境变量 RUPINA_STRUCT_STATES=off → 完全不写任何状态（只写方块名），用于真机二分
// "进不去是不是状态导致的"。
#pragma once

#include "structures/BlockMap.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace rupina::structures {

// 总开关：RUPINA_STRUCT_STATES=off → 只写方块名。进程内只读一次（环境变量不该中途变）。
bool structureStatesDisabled();

// 核对基岩状态值。实测表不可用时只保留方块名，不写未经确认的状态。
class ObservedStates {
public:
    static constexpr char const kFileName[] = "bedrock_states.json";
    // 第二证据源（2026-11-23 D46）：转换期由 tools/nbt2pack.py 按 McSTools j2b 表生成的
    // (方块, 键, 值) 白名单。转换器本来就用同一套离线硬门核对过，所以这里等价于"逐条标记来源"，
    // 运行期不读 24135 条的原始表。
    static constexpr char const kJ2bFileName[] = "j2b_states.json";

    // 加载失败返回 false 并写 message；调用方记录后继续（gate 退化成"丢弃全部状态"）
    bool load(std::filesystem::path const& path, std::string& message);

    // 加载 j2b 白名单（缺失/坏档 = 没有第二证据源，只按 observed，属于可降级状态）
    bool loadJ2b(std::filesystem::path const& path, std::string& message);

    bool loaded() const { return mLoaded; }
    size_t blockCount() const { return mBlocks.size(); }
    size_t j2bBlockCount() const { return mJ2b.size(); }

    // 一个方块的状态键 → 实测值域；键在但值域为空 = 这个键没有任何实测值（同样不许写）
    using KeySpecs = std::map<std::string, std::vector<std::string>>;

    // 原地过滤 states。返回丢弃条数；被丢弃的键追加进 droppedKeys（诊断/日志用）
    size_t gate(std::string const& bedrockName, std::vector<BlockState>& states,
                std::vector<std::string>& droppedKeys) const;

private:
    std::map<std::string, KeySpecs> mBlocks;   // observed（世界库实测）
    std::map<std::string, KeySpecs> mJ2b;      // j2b 白名单（派生数据，见文件头）
    bool mLoaded = false;
};

// 进程内只读一次的实例（从 blockmapDir() 加载；路径不可用 → 未加载 → 丢弃全部状态）
ObservedStates const& structureObservedStates();

} // namespace rupina::structures
