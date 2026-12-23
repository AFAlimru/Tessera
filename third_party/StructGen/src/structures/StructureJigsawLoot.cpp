// 拼图结构的箱子战利品（S5 的拼图侧，S4-⑤ 补齐）：装配 N 片 → 逐片读方块实体的 LootTable。
//
// 不复用单件路径（StructureTemplatePlace.cpp::collectTemplateLoot）：那条路径假设"整座结构 =
// 一个模板"，箱子坐标是"锚点 + 一次旋转"；拼图结构几十片各带自己的 rotation，坐标必须逐片展开
//（公式与 StructureJigsawPlan.cpp::expandPiece 同源 —— 抄成另一套必然漂移）。
//
// 缓存的原因：collectTemplateLoot 会被"结构覆盖的每个区块"各调一次（村庄 11×11 = 121 次），
// 每次重新递归装配（~200 µs）纯属浪费。按 (idSalt, seed, 锚点) 记忆一份战利品表，
// 与 StructureCache 同一取舍：纯记忆，丢了重算结果逐字节相同。
#include "structures/StructureJigsawAssemble.h"

#include "structures/NbtScan.h"
#include "structures/StructureJigsawGeometry.h"
#include "structures/StructureTemplate.h"
#include "structures/StructureTemplateInternal.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace rupina::structures {
namespace {

constexpr int kFileNameCap = 96;
// 一座拼图结构的箱子条数上限：村庄 19 栋房屋各 1 个箱子 + 余量。超出的部分不静默丢，
// 由调用方的 cap 兜底（server 层每区块 16 条，见 StructureNative.cpp 的 PendingLoot）。
constexpr int kLootCacheEntries = 24;
constexpr int kLootCacheSlots   = 2;   // 同一线程交替处理相邻两座结构就够了

struct LootCacheSlot {
    bool              valid = false;
    uint32_t          id    = 0;
    uint64_t          seed  = 0;
    int32_t           originX = 0;
    int32_t           originZ = 0;
    int               count = 0;
    TemplateLootEntry entries[kLootCacheEntries] = {};
};

// thread_local：与 PackTemplateSource / StructureCache 一样是"纯记忆"（多份副本互不影响正确性）
thread_local LootCacheSlot gLootCache[kLootCacheSlots];
thread_local int           gLootNext = 0;

// 一片的方块实体 → 世界坐标的战利品条目；返回写入条数
int collectPieceLoot(AssemblyPiece const& piece, NbtTemplate const& tpl, TemplateLootEntry* out, int cap) {
    if (cap <= 0) return 0;
    int const sx = tpl.size[0];
    int const sz = tpl.size[2];
    int       n  = 0;
    for (NbtBlockEntity const& entity : tpl.blockEntities) {
        if (n >= cap) break;
        std::string loot;
        LootKind    kind = LootKind::Container;
        if (detail::readRootString(entity.nbt, "LootTable", loot) && !loot.empty()) {
            kind = LootKind::Container;   // 箱子类：Java 的根字段 LootTable
        } else if (detail::readRootString(entity.nbt, "loot_table", loot) && !loot.empty()) {
            kind = LootKind::Vault;       // 宝库：config 里的 loot_table（findInCompound 会钻进子 compound）
        } else {
            continue;
        }
        TemplateLootEntry& entry = out[n++];
        entry.kind = kind;
        entry.x = piece.x + jigsaw::rotateLocalX(piece.rotation, entity.x, entity.z, sx, sz);
        entry.y = piece.y + entity.y;
        entry.z = piece.z + jigsaw::rotateLocalZ(piece.rotation, entity.x, entity.z, sx, sz);
        size_t const len = std::min(loot.size(), sizeof(entry.table) - 1);
        std::memcpy(entry.table, loot.data(), len);
        entry.table[len] = '\0';
    }
    return n;
}

// 装配一次，把所有片的箱子收集到 slot 里（已满就停）。返回条数。
int assembleLoot(StructureSpec const& spec, StructureAnchor const& anchor, LootCacheSlot& slot) {
    // 根片位置与 buildJigsawPlan 同一条规则：声明跨度盒的中心（村庄向四边生长）
    int const rootX = anchor.originX + (spec.spanX * kChunkEdge) / 2;
    int const rootZ = anchor.originZ + (spec.spanZ * kChunkEdge) / 2;
    int const depth = spec.jigsawDepth > 0 ? spec.jigsawDepth : kAssemblyMaxDepth;

    // 与 buildJigsawPlan 同一套选项：起点对齐方块（start_jigsaw_name）也决定整座结构的平移，
    // 两边不一致 → 箱子会挂到"计划里没有箱子"的格子上。
    AssemblyOptions const options{spec.useExpansionHack, spec.maxDistanceFromCenter, spec.startJigsawName};
    AssemblyResult        assembled;
    if (!assembleJigsaw(spec.jigsawPool, rootX, anchor.groundY, rootZ, anchor.seed, depth, packTemplateSource(),
                        assembled, options))
        return 0;

    int n = 0;
    for (int i = 0; i < assembled.count && n < kLootCacheEntries; ++i) {
        AssemblyPiece const& piece = assembled.pieces[i];
        char                 file[kFileNameCap] = {};
        templatePathToFile(piece.templatePath, file, sizeof(file));
        NbtTemplate const* tpl = detail::templateFor(file);
        if (!tpl || tpl->blockEntities.empty()) continue;
        n += collectPieceLoot(piece, *tpl, &slot.entries[n], kLootCacheEntries - n);
    }
    return n;
}

} // namespace

int collectJigsawLoot(StructureSpec const& spec, StructureAnchor const& anchor, TemplateLootEntry* out, int cap) {
    if (!out || cap <= 0 || !spec.jigsawPool) return 0;
    for (int i = 0; i < kLootCacheSlots; ++i) {
        LootCacheSlot const& slot = gLootCache[i];
        if (!slot.valid || slot.id != spec.id || slot.seed != anchor.seed || slot.originX != anchor.originX ||
            slot.originZ != anchor.originZ)
            continue;
        int const n = std::min(slot.count, cap);
        std::memcpy(out, slot.entries, size_t(n) * sizeof(TemplateLootEntry));
        return n;
    }

    LootCacheSlot& slot = gLootCache[gLootNext];
    gLootNext           = (gLootNext + 1) % kLootCacheSlots;
    slot.valid          = true;
    slot.id             = spec.id;
    slot.seed           = anchor.seed;
    slot.originX        = anchor.originX;
    slot.originZ        = anchor.originZ;
    slot.count          = assembleLoot(spec, anchor, slot);
    int const n         = std::min(slot.count, cap);
    std::memcpy(out, slot.entries, size_t(n) * sizeof(TemplateLootEntry));
    return n;
}

} // namespace rupina::structures
