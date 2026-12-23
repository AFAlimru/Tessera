#pragma once

// 单件模板放置（S2/S3，2026-11-22 原版结构接管）：把 packs/structures/<族>*.bin 里的

#include "structures/NbtTemplate.h"
#include "structures/StructureCatalog.h"
#include "structures/StructurePlan.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace rupina::structures {

inline constexpr int kMaxTemplateStates = 65534;

// 每线程缓存已解析模板的槽位数。挑选是 (seed,锚点) 的纯函数，同一族在一段区块里会
// 连续命中同一份模板；8 个槽位覆盖"几种结构交替出现"的热点（与 StructureCache 同思路）。
inline constexpr int kTemplateCacheSlots = 8;

// 模板族：一个前缀对应磁盘上一组 <前缀>__*.bin（目录分隔 '／' 在文件名里写成 "__"）。
struct TemplateFamily {
    std::string              prefix;   // "shipwreck/"（末尾带 '/'，与 StructureSpec::templatePrefix 一致）
    std::vector<std::string> files;    // 相对 packs/structures 的文件名，**已排序**（遍历顺序确定）
};

// packs/structures 目录（找不到返回空路径）。与 world/StructureCatalog.cpp 的两个候选同源，
// 但 structures/ 不许 include world/，所以这里自带一份（两处必须一起改）。
std::filesystem::path structurePackDir();

TemplateFamily const* findTemplateFamily(std::string_view prefix);

// 族里所有模板的足迹（格）：maxX × maxZ。用于把 StructureSpec 的 spanX/spanZ 折算成区块数。
// 族不存在返回 false 且不改 out。
bool templateFamilyFootprint(std::string_view prefix, int& maxX, int& maxZ);

// 单件模板装配：把选中的模板摆进 plan（含旋转），返回 false = 本候选不建
// （族不存在 / 模板读不出 / 计划溢出 / 越出声明跨度）。
// 挑选与朝向只由 (spec.id, anchor.seed, anchor.originX/Z) 决定。
bool buildTemplatePlan(StructureSpec const& spec, StructureAnchor const& anchor, StructurePlan& out);

// 状态串表（线程本地、只追加）：模板调色板 → 计划里的 stateId。
// air 族（minecraft:air / cave_air / void_air）返回 0 = 走 StructBlock::Air，
// 这样台基的承重列判定（planVoxelIsAir）只有一条规则。表满返回 0（降级成净空并在日志计数）。
uint16_t internTemplateState(std::string_view stateString);
char const* templateStateName(uint16_t stateId);   // 0 或越界 → nullptr
int         templateStateCount();                  // 诊断用（探针断言"状态没被丢光"）

// 战利品条目来自哪种方块实体（决定 server 层怎么挂表）：
//   Container —— 箱子/木桶/发射器…：根上的 `LootTable`，挂到 RandomizableBlockActorContainerBase
//   Vault     —— 宝库（试炼密室 reward/vault）：表名在 `config.loot_table`（小写、嵌套在 config 里），
//               方块实体是 VaultBlockActor，没有 setLootTable —— 配置字符串在它的公共成员里。
enum class LootKind : uint8_t {
    Container = 0,
    Vault     = 1,
};

struct TemplateLootEntry {
    int32_t x     = 0;
    int32_t y     = 0;
    int32_t z     = 0;
    char    table[72] = {};   // NBT 里的表名原值（"minecraft:chests/ruined_portal"）
    LootKind kind = LootKind::Container;
};

// 收集选中模板的箱子战利品，最多 cap 条；返回条数（0 = 这个模板没有带战利品的箱子）。
// 需要读模板 → 与 buildTemplatePlan 走同一份线程本地模板缓存，不会重复读盘。
int collectTemplateLoot(StructureSpec const& spec, StructureAnchor const& anchor, TemplateLootEntry* out, int cap);

} // namespace rupina::structures
