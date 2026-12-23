// 单件模板的**放置侧**实现（S2/S3）：挑选变体 / 定朝向 / 写计划 / 读箱子战利品表。
//
// 坐标系（与内置生成器一致，见 StructureBuilders.cpp 文件头）：
//   局部 (lx, ly, lz) 相对于锚点区块的世界坐标角，ly = 0 是**地基那一层**（结构坐在台基上）。
//   模板坐标 (tx, ty, tz) 是模板自己的盒子坐标（NbtTemplate::size），ty 向上。
//
// 挑选（确定性来源）：
//   变体 = hash(seed, 锚点区块, 族盐)，朝向 = 另一个盐的同族哈希。
//   两者都只依赖 (seed, 锚点, 描述符)，所以任何区块独立复算得到同一座结构 —— 这是
//   "邻块不复算错位"的前提（StructurePlanner.cpp 的 withinSpan 会再兜一层）。
//
// 数据侧（族扫描/模板缓存/状态串表）在 StructureTemplate.cpp —— 拆文件只为守住 400 行。
#include "structures/StructureTemplateInternal.h"

#include "structures/StructureJigsawAssemble.h"

#include "structures/NbtScan.h"

#include "structures/Log.h"
#include "structures/Hash.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace rupina::structures {
namespace {

// —— 具名哈希盐 ——
constexpr uint32_t kTemplatePickSalt   = 0x53374c31u;   // 'S7L1' 挑哪个模板变体
constexpr uint32_t kTemplateRotateSalt = 0x5337524fu;   // 'S7RO' 挑朝向（0..3 = 顺时针 90° 的倍数）
constexpr int      kRotationCount      = 4;

} // namespace

namespace detail {

// 朝向变换：模板坐标 → 旋转后的盒内坐标。r 为 90° 顺时针的次数。
// 旋转后的 (w, d) 由 rotatedSize 给（调用方据此算原点偏移，必须留在声明跨度内）。
int rotateX(int r, int tx, int tz, int sx, int sz) {
    if (r == 0) return tx;
    if (r == 1) return tz;
    if (r == 2) return sx - 1 - tx;
    return sz - 1 - tz;
}

int rotateZ(int r, int tx, int tz, int sx, int sz) {
    if (r == 0) return tz;
    if (r == 1) return sx - 1 - tx;
    if (r == 2) return sz - 1 - tz;
    return tx;
}

Rotated rotatedSize(int r, int sx, int sz) {
    if (r == 0 || r == 2) return Rotated{sx, sz};
    return Rotated{sz, sx};
}

// 挑选模板 + 朝向 + 原点。失败返回 false（族不存在 / 模板读不出）。
bool resolvePlacement(StructureSpec const& spec, StructureAnchor const& anchor, Placement& out) {
    if (!spec.templatePrefix) return false;
    std::string_view      familyKey;
    std::string_view      tail;
    splitPrefix(spec.templatePrefix, familyKey, tail);
    TemplateFamily const* family = familyOf(familyKey);
    if (!family || family->files.empty()) return false;
    std::string             onlyName;
    std::vector<std::string const*> const files = candidateFiles(spec.templatePrefix, *family, onlyName);
    if (files.empty()) return false;

    int const      sx   = std::max(1, spec.spanX * kChunkEdge);
    int const      sz   = std::max(1, spec.spanZ * kChunkEdge);
    uint32_t const salt = uint32_t(spec.id) ^ uint32_t(anchor.seed >> 32) ^ uint32_t(anchor.seed);
    double const   pick = hash::hashUnit(anchor.originX, anchor.originZ, salt ^ kTemplatePickSalt);
    size_t const   idx  = std::min(files.size() - 1, size_t(pick * double(files.size())));
    NbtTemplate const* tpl = templateFor(*files[idx]);
    if (!tpl) return false;

    int const rot = int(hash::hashUnit(anchor.originX, anchor.originZ, salt ^ kTemplateRotateSalt) *
                        double(kRotationCount)) %
                    kRotationCount;
    Rotated const size = rotatedSize(rot, tpl->size[0], tpl->size[2]);

    // 原点：尽量居中放在锚点区块里，但**必须**整盒留在 [0, span*16) 之内 ——
    // 否则 StructurePlanner 的 withinSpan 会把整座结构判废（那是"写半截"的最后一道闸）。
    int const centeredX = (kChunkEdge - size.w) / 2;
    int const centeredZ = (kChunkEdge - size.d) / 2;
    out.tpl   = tpl;
    out.rot   = rot;
    out.offX  = std::clamp(centeredX, 0, std::max(0, sx - size.w));
    out.offZ  = std::clamp(centeredZ, 0, std::max(0, sz - size.d));
    out.baseY = anchor.groundY;
    return true;
}

} // namespace detail

} // namespace rupina::structures

namespace rupina::structures {
bool buildTemplatePlan(StructureSpec const& spec, StructureAnchor const& anchor, StructurePlan& out) {
    detail::Placement place;
    if (!detail::resolvePlacement(spec, anchor, place)) return false;
    NbtTemplate const& tpl = *place.tpl;
    int const          sx  = tpl.size[0];
    int const          sz  = tpl.size[2];

    // 整座单件模板 = 一个片盒（与拼图同一个口径：地形适配只看片盒，不看整座结构的足迹）
    detail::Rotated const boxSize = detail::rotatedSize(place.rot, sx, sz);
    out.addPieceBox(anchor.originX + place.offX, place.baseY, anchor.originZ + place.offZ,
                    anchor.originX + place.offX + boxSize.w - 1, place.baseY + tpl.size[1] - 1,
                    anchor.originZ + place.offZ + boxSize.d - 1);

    // 调色板 → stateId（每个模板只映射一次，体素循环里只查这个数组）
    std::vector<uint16_t> paletteState(tpl.palette.size(), 0);
    for (size_t i = 0; i < tpl.palette.size(); ++i) paletteState[i] = internTemplateState(tpl.palette[i]);

    for (NbtVoxel const& v : tpl.voxels) {
        int const lx = place.offX + detail::rotateX(place.rot, v.x, v.z, sx, sz);
        int const lz = place.offZ + detail::rotateZ(place.rot, v.x, v.z, sx, sz);
        int const wy = place.baseY + v.y;
        uint16_t const state = v.blockIndex < paletteState.size() ? paletteState[v.blockIndex] : 0;
        if (state == 0) {
            out.put(anchor.originX + lx, wy, anchor.originZ + lz, StructBlock::Air);   // 净空：显式挖出内部
        } else {
            out.putState(anchor.originX + lx, wy, anchor.originZ + lz, state);
        }
    }
    return true;
}

int collectTemplateLoot(StructureSpec const& spec, StructureAnchor const& anchor, TemplateLootEntry* out, int cap) {
    if (!out || cap <= 0) return 0;
    // 拼图结构（村庄/前哨/古城…）：整座结构是几十片，各有自己的模板与旋转 → 走拼图侧收集
    if (spec.jigsawPool) return collectJigsawLoot(spec, anchor, out, cap);
    detail::Placement place;
    if (!detail::resolvePlacement(spec, anchor, place)) return 0;
    NbtTemplate const& tpl = *place.tpl;
    int const          sx  = tpl.size[0];
    int const          sz  = tpl.size[2];
    int                n   = 0;

    for (NbtBlockEntity const& entity : tpl.blockEntities) {
        if (n >= cap) break;
        std::string loot;
        LootKind    kind = LootKind::Container;
        if (detail::readRootString(entity.nbt, "LootTable", loot) && !loot.empty()) {
            kind = LootKind::Container;
        } else if (detail::readRootString(entity.nbt, "loot_table", loot) && !loot.empty()) {
            kind = LootKind::Vault;   // 宝库 config.loot_table（与拼图侧同一条口径）
        } else {
            continue;
        }
        int const lx = place.offX + detail::rotateX(place.rot, entity.x, entity.z, sx, sz);
        int const lz = place.offZ + detail::rotateZ(place.rot, entity.x, entity.z, sx, sz);
        TemplateLootEntry& entry = out[n++];
        entry.x                  = anchor.originX + lx;
        entry.y                  = place.baseY + entity.y;
        entry.z                  = anchor.originZ + lz;
        entry.kind               = kind;
        // 定长拷贝（不用 printf 族：R410 要求日志/输出统一走 Diag，这里只是搬数据）
        size_t const n2 = std::min(loot.size(), sizeof(entry.table) - 1);
        std::memcpy(entry.table, loot.data(), n2);
        entry.table[n2] = '\0';
    }
    return n;
}

} // namespace rupina::structures
