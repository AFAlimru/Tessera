// 群系 id 表（结构层的**自包含拷贝**，不依赖 Rupina 的 features/Climate.h）。
//
// 为什么要在 StructGen 里有一份：本库要能被任意插件链接，不能 include 上位项目的 features 头。
// 这里只保留结构标签用得到的东西：`BiomeId` 枚举（位序号 = biome_tags.json 的 bits 位序号）、
// `biomeName()`、`biomeFromName()`。**枚举顺序/名字必须与 `mods/Rupina/src/features/Climate.h`
// 逐项一致**——两边不一致时 biome_tags 的位图会整体错位。一致性由
// `mods/Rupina/tests/nbt_probe.cpp` 的「群系表同源」一节对拍（逐 id 比名字 + 名字回落）。
//
// 追加规则（与 Rupina 相同）：只能往 `Count` 前面**追加**，不允许改既有 id/顺序。
#pragma once

#include <cstdint>
#include <cstring>

namespace rupina::structures {

enum class BiomeId : uint8_t {

    DeepOcean = 0,
    Ocean,
    FrozenOcean,
    Beach,
    ColdBeach,
    River,
    FrozenRiver,
    IcePlains,
    Taiga,
    SnowyTaiga,
    Plains,
    Meadow,
    Forest,
    BirchForest,
    DarkForest,
    CherryGrove,
    GiantForest,
    Swampland,
    Jungle,
    Savanna,
    AridBasin,
    Desert,
    Mesa,
    ExtremeHills,
    StonyPeaks,
    // ── 追加：原版群系补全（只追加，不改既有 id）──
    SnowyPlains,        // 雪原（原 ice_plains 的正式名）
    SnowyMountains,     // 雪山
    JaggedPeaks,        // 尖峭山峰
    FrozenPeaks,        // 冰封山峰
    StonyShore,         // 石岸
    WindsweptHills,     // 风袭丘陵
    WindsweptGravelly,  // 风袭砂砾丘陵
    WindsweptForest,    // 风袭森林
    WindsweptSavanna,   // 风袭热带草原
    SavannaPlateau,     // 热带高原
    Badlands,           // 恶地
    ErodedBadlands,     // 风蚀恶地
    WoodedBadlands,     // 疏林恶地
    FlowerForest,       // 繁花森林
    SunflowerPlains,    // 向日葵平原
    OldGrowthBirch,     // 原始桦木森林
    OldGrowthPine,      // 原始松木针叶林
    OldGrowthSpruce,    // 原始云杉针叶林
    MushroomFields,     // 蘑菇岛
    MangroveSwamp,      // 红树林沼泽
    SparseJungle,       // 稀疏丛林
    BambooJungle,       // 竹林
    Grove,              // 雪林（山坡针叶林）
    SnowySlopes,        // 积雪山坡
    DeepDark,           // 深暗之域
    LushCaves,          // 繁茂洞穴
    DripstoneCaves,     // 滴水石洞穴
    SulfurCaves,        // 硫黄洞穴（BDS 1.26.60 新增洞穴群系）
    IceCaves,           // 冰封洞穴（同上）
    DappledForest,      // 斑驳森林（Bedrock 独有森林变种）
    PaleGarden,         // 苍白之园（JE 1.21.4+ 同名；温度 0.70 / 湿度 0.80）
    FlowerGarden,       // 花园群系（多品种花密生）
    Oasis,              // 绿洲（沙漠河岸）
    Count,
};

inline char const* biomeName(BiomeId id) {
    switch (id) {

    case BiomeId::DeepOcean: return "deep_ocean";
    case BiomeId::Ocean: return "ocean";
    case BiomeId::FrozenOcean: return "frozen_ocean";
    case BiomeId::Beach: return "beach";
    case BiomeId::ColdBeach: return "cold_beach";
    case BiomeId::River: return "river";
    case BiomeId::FrozenRiver: return "frozen_river";
    case BiomeId::IcePlains: return "ice_plains";
    case BiomeId::Taiga: return "taiga";
    case BiomeId::SnowyTaiga: return "snowy_taiga";
    case BiomeId::Plains: return "plains";
    case BiomeId::Meadow: return "meadow";
    case BiomeId::Forest: return "forest";
    case BiomeId::BirchForest: return "birch_forest";
    case BiomeId::DarkForest: return "dark_forest";
    case BiomeId::CherryGrove: return "cherry_grove";
    case BiomeId::GiantForest: return "giant_forest";
    case BiomeId::Swampland: return "swampland";
    case BiomeId::Jungle: return "jungle";
    case BiomeId::Savanna: return "savanna";
    case BiomeId::AridBasin: return "arid_basin";
    case BiomeId::Desert: return "desert";
    case BiomeId::Mesa: return "mesa";
    case BiomeId::ExtremeHills: return "extreme_hills";
    case BiomeId::StonyPeaks: return "stony_peaks";
    case BiomeId::SnowyPlains: return "snowy_plains";
    case BiomeId::SnowyMountains: return "snowy_mountains";
    case BiomeId::JaggedPeaks: return "jagged_peaks";
    case BiomeId::FrozenPeaks: return "frozen_peaks";
    case BiomeId::StonyShore: return "stony_shore";
    case BiomeId::WindsweptHills: return "windswept_hills";
    case BiomeId::WindsweptGravelly: return "windswept_gravelly_hills";
    case BiomeId::WindsweptForest: return "windswept_forest";
    case BiomeId::WindsweptSavanna: return "windswept_savanna";
    case BiomeId::SavannaPlateau: return "savanna_plateau";
    case BiomeId::Badlands: return "badlands";
    case BiomeId::ErodedBadlands: return "eroded_badlands";
    case BiomeId::WoodedBadlands: return "wooded_badlands";
    case BiomeId::FlowerForest: return "flower_forest";
    case BiomeId::SunflowerPlains: return "sunflower_plains";
    case BiomeId::OldGrowthBirch: return "old_growth_birch_forest";
    case BiomeId::OldGrowthPine: return "old_growth_pine_taiga";
    case BiomeId::OldGrowthSpruce: return "old_growth_spruce_taiga";
    case BiomeId::MushroomFields: return "mushroom_fields";
    case BiomeId::MangroveSwamp: return "mangrove_swamp";
    case BiomeId::SparseJungle: return "sparse_jungle";
    case BiomeId::BambooJungle: return "bamboo_jungle";
    case BiomeId::Grove: return "grove";
    case BiomeId::SnowySlopes: return "snowy_slopes";
    case BiomeId::DeepDark: return "deep_dark";
    case BiomeId::LushCaves: return "lush_caves";
    case BiomeId::DripstoneCaves: return "dripstone_caves";
    case BiomeId::SulfurCaves: return "sulfur_caves";
    case BiomeId::IceCaves: return "ice_caves";
    case BiomeId::DappledForest: return "dappled_forest";
    case BiomeId::PaleGarden: return "pale_garden";
    case BiomeId::FlowerGarden: return "flower_garden";
    case BiomeId::Oasis: return "oasis";
    default: return "plains";
    }
}

// 名字 → 枚举（data/trees.json / biome_tags.json 的群系键）。未知名字返回 BiomeId::Count。
inline BiomeId biomeFromName(char const* name) {
    if (name == nullptr) return BiomeId::Count;
    for (uint8_t i = 0; i < uint8_t(BiomeId::Count); ++i) {
        BiomeId const id = BiomeId(i);
        if (std::strcmp(biomeName(id), name) == 0) return id;
    }
    return BiomeId::Count;
}

} // namespace rupina::structures
