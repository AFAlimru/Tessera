// 转换 Java 方块名称和状态。找不到名称映射时返回 Unmapped，由调用方决定如何处理。
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rupina::structures {

struct BlockState {
    std::string key;
    std::string value;
};

enum class BlockKind : uint8_t {
    Mapped = 0,   // 有映射
    Filtered = 1, // 识别但不写（jigsaw / structure_block / structure_void）
    Dropped = 2,  // 识别但丢弃（air / cave_air）
    Unmapped = 3, // 表里没有 → 调用方决定（换占位 + 计数）
};

// 附加层（基岩 subchunk 第二层）：waterlogged / 隐含水层方块映射后要写的水层。
struct BlockMapExtra {
    std::string name;
    std::vector<BlockState> states;
};

struct BlockMapResult {
    BlockKind kind = BlockKind::Unmapped;
    std::string name;                     // 映射后的 Bedrock 名；Filtered/Dropped/Unmapped 时为空
    std::vector<BlockState> states;       // 按 key 排序
    std::vector<std::string> droppedKeys; // 因 Bedrock 无对应状态而被丢弃的 Java 键（诊断/日志）
    std::optional<BlockMapExtra> extra;   // 非空 = 该格还要写附加层（目前是 water）
};

class BlockMap {
public:
    static constexpr char const kDefaultPath[] = "packs/structures/blockmap.json";
    static constexpr char const kFamiliesFile[] = "state_families.json";

    // 加载失败时返回 false，并在 message 中说明原因。
    bool load(std::filesystem::path const& path, std::string& message);

    bool loaded() const { return mLoaded; }
    size_t nameCount() const { return mNames.size(); }
    size_t ruleCount() const { return mRules.size(); }
    size_t familyCount() const { return mFamilies.size(); }
    std::string const& fallback() const { return mFallback; }

    BlockMapResult map(std::string_view javaName, std::span<BlockState const> states) const;
    BlockMapResult mapStateString(std::string_view javaState) const;

    // 一条状态键规则：Java 键 → Bedrock 键 + 值映射 / 类型 / 丢弃
    struct StateRule {
        std::string to;                            // Bedrock 键（空 = 同名）
        std::string type;                          // "bool"/"int"/"string"
        std::map<std::string, std::string> map;    // Java 值 → Bedrock 值（字符串形态）
        bool drop = false;
    };
    // 一个方块族：名字后缀匹配 + 状态键规则（state_families.json 的 families）
    struct Family {
        std::string name;
        std::vector<std::string> match;
        std::map<std::string, StateRule> java;
        std::map<std::string, std::string> add;
    };
    // 一条方块的状态规则（从 blockmap.json 的 "states" 读入，老格式）
    struct Rule {
        struct When {
            std::string key;
            std::string is;
            std::map<std::string, std::string> set;
        };
        std::vector<std::string> drop;
        std::map<std::string, std::pair<std::string, std::map<std::string, std::string>>> rename;
        std::map<std::string, std::string> add;
        std::vector<When> when;
    };

private:
    bool loadFamilies(std::filesystem::path const& path, std::string& message);
    Family const* familyOf(std::string const& name) const;
    std::string doubleName(std::string const& name) const;
    void mapWithFamily(Family const& family, std::span<BlockState const> states, BlockMapResult& out) const;
    void mapWithRule(Rule const& rule, std::span<BlockState const> states, BlockMapResult& out) const;
    void applyGlobal(std::string const& key, std::string const& value, std::map<std::string, std::string>& out,
                     std::vector<std::string>& dropped) const;

    std::map<std::string, std::string> mNames;
    std::map<std::string, Rule> mRules;
    std::vector<std::string> mFilter;
    std::vector<std::string> mDrop;
    std::vector<std::string> mConnectors;   // jigsaw：方块不摆（连接器由 NbtTemplate 单独保存）
    std::vector<Family> mFamilies;
    std::map<std::string, StateRule> mGlobal;
    std::map<std::string, std::string> mDoubleNames;   // nameOverrides：*_slab + type=double → 独立双半砖
    std::string mFallback = "minecraft:stone";
    bool mLoaded = false;
};

// "minecraft:oak_stairs[facing=north,half=top]" ↔ (name, states)；规则必须与 tools/blockmap_rules.py 一致
bool parseStateString(std::string_view text, std::string& name, std::vector<BlockState>& states);
std::string renderStateString(std::string_view name, std::span<BlockState const> states);

} // namespace rupina::structures
