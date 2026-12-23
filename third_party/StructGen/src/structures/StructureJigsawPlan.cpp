// 拼图第四步（S4-④）：装配结果 → **一个大计划**（落块的直接输入）。
//
// 一个大计划而不是每片一个计划：台基（server/StructureNativeApron.cpp）按计划的承重列垫土/挖空，
// 36 片各算一遍会把同一列垫/挖多次 —— 谁先谁后决定最终高度（"台基打架"）；一个大计划一次算完、
// 按整体包围盒铺，不存在顺序问题。切片与去重都与片数无关：切片按区块矩形过滤，去重靠开放寻址表
//（同格后写覆盖先写），所以"每方块恰好写一次"不变。
//
// 与单件模板（StructureTemplatePlace.cpp）的区别：那边"一个模板居中摆一次"，这里逐片按各自
// rotation 展开；旋转公式是同一套（r=1 → (x,z) → (z, sizeX-1-x)），直接复用装配器的
// jigsaw::rotateLocalX/Z —— 装配阶段算包围盒用的就是它们，抄成另一套必然漂移。
//
// 第二遍（S4-⑤ 补充）：每片的 jigsaw 连接器按 Java 的 `jigsaw_replacement` 处理器把
// `final_state` 补成一格普通方块 —— 转换器把 jigsaw 方块从调色板里过滤掉了（它不该被摆放），
// 不补这一格，古城墙上就会缺 3759 个方块（每模板每连接器一个洞）。
//
#include "structures/StructureJigsawAssemble.h"

#include "structures/Log.h"
#include "structures/BlockMap.h"
#include "structures/BlockmapPaths.h"
#include "structures/NbtScan.h"
#include "structures/ObservedStates.h"
#include "structures/StructureJigsawGeometry.h"
#include "structures/StructureTemplate.h"
#include "structures/StructureTemplateInternal.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rupina::structures {
namespace {

// 模板路径 → 磁盘文件名后的定长缓冲（与 StructureJigsawAssemble.cpp 的 file[96] 同源：
// 原版最长结构路径 48 字符 + "minecraft:" 前缀 + ".bin" 后缀，96 有 2 倍余量）。
constexpr int kFileNameCap = 96;

void expandPieceFinalStates(AssemblyPiece const& piece, NbtTemplate const& tpl, StructurePlan& out);

// 调色板 → stateId（每片一次）。缓冲由调用方复用：`s 片 × 每片几十条` 不是热点，
// 但"每片都新建一个 vector"会给一村庄 36 次堆分配，没必要。
void internPalette(NbtTemplate const& tpl, std::vector<uint16_t>& out) {
    out.resize(tpl.palette.size());
    for (size_t i = 0; i < tpl.palette.size(); ++i) out[i] = internTemplateState(tpl.palette[i]);
}

bool expandPiece(AssemblyPiece const& piece, StructurePlan& out, std::vector<uint16_t>& paletteState) {
    char file[kFileNameCap] = {};
    templatePathToFile(piece.templatePath, file, sizeof(file));
    NbtTemplate const* tpl = detail::templateFor(file);
    if (!tpl) return false;
    internPalette(*tpl, paletteState);

    int const sx  = tpl->size[0];
    int const sz  = tpl->size[2];
    int const rot = piece.rotation;
    // 片盒 = 本片模板盒旋转后的世界包围盒。地形适配（古城的 beard_box 掏洞、试炼密室的
    // encapsulate 密封）**只认它**：古城跨度 15×15 区块，按足迹挖会挖出一整条空管。
    // 装配结果在缓存里，盒与体素同源同序 → 每覆盖区块复算出的盒逐位相同。
    jigsaw::Box const box = jigsaw::boxFor(piece.x, piece.y, piece.z, tpl->size[0], tpl->size[1], tpl->size[2], rot);
    out.addPieceBox(box.minX, box.minY, box.minZ, box.maxX, box.maxY, box.maxZ);
    for (NbtVoxel const& v : tpl->voxels) {
        int32_t const wx = piece.x + jigsaw::rotateLocalX(rot, v.x, v.z, sx, sz);
        int32_t const wy = piece.y + v.y;
        int32_t const wz = piece.z + jigsaw::rotateLocalZ(rot, v.x, v.z, sx, sz);
        uint16_t const state = v.blockIndex < paletteState.size() ? paletteState[v.blockIndex] : 0;
        if (state == 0) {
            out.put(wx, wy, wz, StructBlock::Air);   // 净空：把结构内部从地形里掏出来
        } else {
            out.putState(wx, wy, wz, state);
        }
    }
    // 最后补本片 jigsaw 方块的 final_state：jigsaw 格不在模板体素里，所以"体素先写、final_state 后写"
    // 一定不会覆盖本片自己的方块；更早落下的父片在同一格仍可能被子片覆盖（原版也是先父后子）。
    expandPieceFinalStates(piece, *tpl, out);
    return true;
}

// ── jigsaw 方块的 final_state（Java 的 jigsaw_replacement 处理器）──
//
// 转换器把 `minecraft:jigsaw` 从调色板里过滤掉（它不该被摆放），于是每个连接器原来占的那一格
// 成了洞。原版在摆片时会把这一格换成 NBT 里的 `final_state`（古城墙上 3759 格）。
// final_state 是 **Java** 状态串，必须过 blockmap（与调色板转换同一张表、同一套规则），
// 否则 `shape`/`waterlogged` 这类 Java 键会原样落进计划。
struct FinalStateStats {
    uint64_t applied  = 0;   // 真的补进计划的 final_state 格数（含被后写的同格覆盖）
    uint64_t filtered = 0;   // structure_void / jigsaw / structure_block：Java 语义就是"不写"
    uint64_t unmapped = 0;   // 表里没有这个名字/串解析不出来 → 跳过（与转换器对待调色板一致）
    uint64_t missing  = 0;   // 连接器 NBT 里没有 final_state 字段
    uint64_t gated    = 0;   // 被实测门丢掉至少一个状态键的格数（丢键不丢方块）
};

thread_local FinalStateStats gFinalStates;
thread_local char            gFirstUnmappedFinalState[96] = {};   // 首个未映射串（只为此打一行日志）
thread_local char            gFirstGated[96] = {};                // 首个被实测门丢键的 final_state 串

// blockmap.json 第一次用到时才读（纯只读表，函数局部 static：语言保证线程安全初始化）
BlockMap const* finalStateBlockMap() {
    static BlockMap const map = [] {
        BlockMap    loaded;
        std::string why;
        (void)loaded.load(blockmapDir() / "blockmap.json", why);
        if (!loaded.loaded())
            logInfo("[struct] final_state 映射表不可用 | {} → 本线程不补 final_state 体素（结构其余照常）", why);
        return loaded;
    }();
    return map.loaded() ? &map : nullptr;
}

// 一个连接器 → 一格计划体素。返回 false = 这一格不写。
bool finalStateStateId(BlockMap const* map, std::string const& java, uint16_t& stateId) {
    std::string             name;
    std::vector<BlockState> states;
    if (!parseStateString(java, name, states) || name.empty()) {
        ++gFinalStates.unmapped;
        return false;
    }
    if (!map) {
        ++gFinalStates.unmapped;   // 表不可用：已由 finalStateBlockMap 记过一次
        return false;
    }
    BlockMapResult const mapped = map->map(name, states);
    if (mapped.kind == BlockKind::Filtered) {
        ++gFinalStates.filtered;   // structure_void 等：原版也是"结构不碰这一格"
        return false;
    }
    if (mapped.kind == BlockKind::Unmapped) {
        if (gFirstUnmappedFinalState[0] == '\0') {
            std::string const text = java.size() < sizeof(gFirstUnmappedFinalState) - 1
                                         ? java
                                         : java.substr(0, sizeof(gFirstUnmappedFinalState) - 1);
            std::copy(text.begin(), text.end(), gFirstUnmappedFinalState);
            logInfo("[struct] final_state 未映射 | 首例={}（本线程记一次；这一格不写，其余照常）", java);
        }
        ++gFinalStates.unmapped;
        return false;
    }
    // Mapped → 映射后的 Bedrock 状态串；Dropped（air/cave_air）→ 净空（internTemplateState 返回 0）
    std::vector<BlockState> kept = mapped.states;
    std::vector<std::string> gatedKeys;
    structureObservedStates().gate(mapped.name, kept, gatedKeys);   // 实测门：没实测过的状态值不写
    if (!gatedKeys.empty()) {
        ++gFinalStates.gated;
        if (gFirstGated[0] == '\0') {
            std::string const text = java.substr(0, sizeof(gFirstGated) - 1);
            std::copy(text.begin(), text.end(), gFirstGated);
            logInfo("[struct] final_state 实测门丢键 | 首例={} → {}{} | 丢键 {} 个（没实测过的状态值不写）",
                    java, mapped.name, renderStateString(mapped.name, kept), gatedKeys.size());
        }
    }
    stateId = mapped.kind == BlockKind::Dropped ? internTemplateState("minecraft:air")
                                                : internTemplateState(renderStateString(mapped.name, kept));
    return true;
}

// 一片的所有连接器 → 计划。**必须在这片的模板体素之后调用**：jigsaw 方块原来占的格不在模板体素里，
// 先写体素再写 final_state，才不会把这一片自己的方块覆盖掉（更早落下的父片在同一格仍可能被子片覆盖，
// 那与原版"先摆父片、再摆子片"的顺序一致）。
void expandPieceFinalStates(AssemblyPiece const& piece, NbtTemplate const& tpl, StructurePlan& out) {
    BlockMap const* map = finalStateBlockMap();
    int const       sx  = tpl.size[0];
    int const       sz  = tpl.size[2];
    int const       rot = piece.rotation;
    for (NbtConnector const& joint : tpl.connectors) {
        std::string java;
        if (!detail::readRootString(joint.nbt, "final_state", java) || java.empty()) {
            ++gFinalStates.missing;
            continue;
        }
        // 未映射/过滤掉的两种"不写"在 finalStateStateId 里已经分开计数
        uint16_t stateId = 0;
        if (!finalStateStateId(map, java, stateId)) continue;
        int32_t const wx = piece.x + jigsaw::rotateLocalX(rot, joint.x, joint.z, sx, sz);
        int32_t const wy = piece.y + joint.y;
        int32_t const wz = piece.z + jigsaw::rotateLocalZ(rot, joint.x, joint.z, sx, sz);
        if (stateId == 0) out.put(wx, wy, wz, StructBlock::Air);
        else out.putState(wx, wy, wz, stateId);
        ++gFinalStates.applied;
    }
}

} // namespace

bool buildJigsawPlan(StructureSpec const& spec, StructureAnchor const& anchor, StructurePlan& out) {
    if (!spec.jigsawPool) return false;

    int const rootX = anchor.originX + (spec.spanX * kChunkEdge) / 2;
    int const rootZ = anchor.originZ + (spec.spanZ * kChunkEdge) / 2;
    int const depth = spec.jigsawDepth > 0 ? spec.jigsawDepth : kAssemblyMaxDepth;

    // 装配参数来自原版 structure 定义（S4-⑤）：影响片怎么落，一个都不能猜
    AssemblyOptions const options{spec.useExpansionHack, spec.maxDistanceFromCenter, spec.startJigsawName};
    AssemblyResult        assembled;
    if (!assembleJigsaw(spec.jigsawPool, rootX, anchor.groundY, rootZ, anchor.seed, depth, packTemplateSource(),
                        assembled, options)) {
        return false;   // 池不存在/装不出任何一片：本候选不建（确定性结论，可缓存为空计划）
    }

    // 容量：一座村庄可达数万体素。调用方（StructureCache::claim）本应已经给足，
    // 这里再兜一层 —— 计划此刻是空的，改容量不丢数据。
    if (out.capacity() < kMaxPlanVoxelsLarge) out.setCapacity(kMaxPlanVoxelsLarge);
    out.setAnchor(anchor.originX, anchor.originZ, anchor.groundY);

    std::vector<uint16_t> paletteState;
    for (int i = 0; i < assembled.count; ++i) {
        if (!expandPiece(assembled.pieces[i], out, paletteState)) return false;
    }
    return true;
}

JigsawFinalStateStats jigsawFinalStateStats() {
    JigsawFinalStateStats stats;
    stats.applied  = gFinalStates.applied;
    stats.filtered = gFinalStates.filtered;
    stats.unmapped = gFinalStates.unmapped;
    stats.missing  = gFinalStates.missing;
    return stats;
}

void resetJigsawFinalStateStats() {
    gFinalStates = FinalStateStats{};
    gFirstUnmappedFinalState[0] = '\0';
}

} // namespace rupina::structures
