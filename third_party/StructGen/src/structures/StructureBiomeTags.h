#pragma once

// 原版 `has_structure/*` 群系标签表（A：biomes 标签展开）。
//
// 数据链：用户 jar 的 data/minecraft/tags/worldgen/biome/has_structure/*.json
//         → tools/gen_biome_tags.py 递归展开 + 折成我们的 BiomeId
//         → packs/structures/biome_tags.json（自建映射表，随 packs 发布）
//         → 本文件（加载 + 位图）
//
// 为什么要展开：worldgen/structure/*.json 只写一个标签引用（"#minecraft:has_structure/xxx"），
// 真正的"这座结构能长在哪些群系"要查标签、标签里还可能嵌标签（mineshaft 就嵌了 9 个）。
// 不展开就只能像旧代码那样靠结构集 id 的白名单猜维度 —— 那正是"一塌糊涂"的来源。

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace rupina::structures {

// 群系位图：位序号 = BiomeId 的整数值。0 = 不限（数据里没写 biomes）。
using BiomeMask = uint64_t;

// 维度（由标签展开结果判定，不是白名单）：下界/末地的群系在我们的 BiomeId 里没有对应项，
// 折叠后群系列表为空 → 这两维的结构永远不会落位。
enum class StructureDim : uint8_t {
    Overworld = 0,
    Nether    = 1,
    End       = 2,
};

struct BiomeTagEntry {
    std::string  tag;                      // "minecraft:has_structure/ancient_city"
    BiomeMask    mask          = 0;         // 展开后我们群系的位图
    int32_t      javaBiomes    = 0;         // 原版展开条数（探针/报告的分子）
    int32_t      ourBiomes     = 0;         // 折叠到我们的 BiomeId 条数
    StructureDim dimension     = StructureDim::Overworld;
    // 每个群系的名（我们的 BiomeId 名，按原版顺序）。诊断/探针要能列出"允许哪些群系"。
    std::vector<std::string> biomeNames;
};

// 一张只读表。加载失败 → loaded=false + message 说明原因（不抛异常、不猜）。
struct BiomeTagTable {
    std::vector<BiomeTagEntry> entries;    // 按 tag 名排序（std::map 插入 → 遍历顺序确定）
    std::string                source;     // 实际读到的路径
    std::string                message;    // 一句话总结（进日志 / 探针）
    bool                       loaded = false;

    // 查一条；没有返回 nullptr（不静默造一条空的）
    BiomeTagEntry const* find(std::string_view tag) const;
};

// 解析 biome_tags.json。文件缺失 / JSON 坏 / 版本不符 → loaded=false 且 message 说明原因。
BiomeTagTable loadBiomeTags(std::filesystem::path const& path);

// 找 biome_tags.json：先 "mods/Rupina/packs/structures/..."，再 "packs/structures/..."。
// 都找不到返回空串（调用方据此把"没有群系数据"记成降级，而不是假装不限）。
std::string findBiomeTagsPath();

// 进程级发布点（函数局部 static，加载期状态；热路径只读）。与 world::structureCatalog() 同一纪律。
BiomeTagTable const& biomeTagTable();

// "#minecraft:has_structure/x" → "minecraft:has_structure/x"；没有 '#' 时原样返回。
std::string_view normalizeTag(std::string_view raw);

char const* structureDimName(StructureDim dim);

// 位图 → 群系名列表（按位序；用于日志/探针）。mask==0 → 空列表（"不限"另有语义）。
std::vector<std::string> biomeMaskNames(BiomeMask mask);

} // namespace rupina::structures
