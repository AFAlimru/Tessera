#pragma once

// 拼图（jigsaw）第一步：模板池解析 —— 只读数据、不装配（S4）。

#include "structures/NbtTemplate.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rupina::structures {

// 池元素种类（Java 的 element_type 去命名空间后）
enum class PoolElementKind : uint8_t {
    Single      = 0,   // minecraft:single_pool_element —— 摆一个模板
    LegacySingle = 1,  // minecraft:legacy_single_pool_element —— 同上（旧版兼容）
    List        = 2,   // minecraft:list_pool_element —— 元素本身又是一串模板
    Feature     = 3,   // minecraft:feature_pool_element —— 原版 feature，本轮不摆
    Empty       = 4,   // minecraft:empty_pool_element —— 空占位
    Unknown     = 5,
};

char const* poolElementKindName(PoolElementKind kind);

struct PoolElement {
    PoolElementKind kind      = PoolElementKind::Unknown;
    int             weight    = 1;
    std::string     location;    // "minecraft:village/plains/houses/plains_small_house_1"（模板路径）
    std::string     projection;  // "rigid" / "terrain_matching"
    int             processors = 0;   // 处理器个数（"minecraft:empty" 记 0）
};

struct VanillaPool {
    std::string              id;        // "minecraft:village/plains/houses"
    std::string              fallback;  // 池耗尽时回落到的池（空 = 没有）
    std::vector<PoolElement> elements;
    int                      unsupported = 0;   // feature/empty/unknown 的个数
    int                      templates   = 0;   // 能摆模板的元素个数（single + legacy + list）
};

struct JigsawWorldgen {
    std::vector<VanillaPool> pools;
    int         poolsSeen   = 0;   // template_pool 对象的键数
    int         poolsLoaded = 0;
    int         elements    = 0;
    int         byKind[6]   = {};  // 与 PoolElementKind 一一对应
    int         issues      = 0;
    std::string source;
    std::string message;
    bool        loaded = false;
};

// 解析 worldgen.json 的 template_pool。文件缺失/JSON 坏/根结构不对 → loaded=false + message。
JigsawWorldgen loadJigsawPools(std::filesystem::path const& path);

// 同一个 worldgen.json 的路径（与 StructureVanilla 的两个候选同源）
std::filesystem::path jigsawWorldgenPath();

// 解析结果缓存（线程本地、懒加载一次）：worldgen.json 426 KB，装配热路径不能每片都重解析
// （实测每解析一次 ~6 ms，占总耗时 99%）。与 StructureCache 同一取舍：纯记忆，丢了重算也一样。
JigsawWorldgen const& cachedJigsawPools();

struct TemplateConnector {
    int16_t x = 0;
    int16_t y = 0;
    int16_t z      = 0;
    uint8_t facing = 0;   // 0=down 1=up 2=north 3=south 4=west 5=east：连接器的伸出方向
    char    name[64]       = {};
    char    target[64]     = {};
    char    pool[64]       = {};
    char    joint[16]      = {};
    char    finalState[64] = {};
};

int collectConnectors(NbtTemplate const& tpl, TemplateConnector* out, int cap);

} // namespace rupina::structures
