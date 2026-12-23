// 拼图第三步（S4）：递归装配实现。引擎只认 JigsawTemplateSource 接口（见头文件）。
//
// 三道防死循环的闸（单测逐条验）：
//   ① 深度：depth ≥ maxDepth 的连接器不再展开
//   ② 队列：待对接连接器上限 kAssemblyFrontierCap，超了丢弃新来的（记 rejected）
//   ③ 片数：piece 上限 kAssemblyMaxPieces
// 另外 `target == minecraft:empty`（或空）是**合法死端**，直接记 deadEnds 跳过 —— 原版就靠它收尾。
//
// 碰撞（S4-⑤ 起，原版 JigsawPlacement.Placer 语义）：
//   · 每片属于一个"可行空间"；候选必须整盒在边界内、且不与同空间的已占盒子相交；
//   · 父连接器出口那一格落在父片装配盒内 ⇒ 子片是"嵌进去"的，换到父片内部空间
//     （边界 = 父片装配盒，父片自己不算占用）→ 允许与父片相交，与兄弟仍不许；
//   · use_expansion_hack=true 时，候选的装配盒向上扩到"最高可能子片 + 1"，
//     否则 2 格高的街道盒子永远装不下 7 格高的房屋（S4-④ 的 F1：村庄只有街道没有房屋）。
#include "structures/StructureJigsawAssemble.h"

#include "structures/Log.h"
#include "structures/StructureJigsawCollision.h"
#include "structures/StructureJigsawJoints.h"
#include "structures/StructureJigsawGeometry.h"
#include "structures/StructureJigsawPick.h"
#include "structures/StructureTemplate.h"
#include "structures/StructureTemplateInternal.h"
#include "structures/StructureTemplateMissing.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

namespace rupina::structures {
namespace {

// "不设距离门"时根空间的边界（格）：比任何可能装配出的结构都大，等价于原版"不判外包围盒"
constexpr int32_t kUnboundedSpan = 1 << 24;

} // namespace

char const* rejectReasonName(RejectReason reason) {
    switch (reason) {
        case RejectReason::DepthLimit: return "深度到顶";
        case RejectReason::NoPool: return "池不存在";
        case RejectReason::EmptyPool: return "池里没有可摆元素";
        case RejectReason::TemplateUnreadable: return "模板读不出";
        case RejectReason::NoConnector: return "无匹配连接器";
        case RejectReason::Overlap: return "包围盒相交/越界";
        case RejectReason::OutsideParent: return "超出父片盒子";
        case RejectReason::Attempts: return "候选试满未落下";
        case RejectReason::FrontierFull: return "待对接队列满";
        case RejectReason::PieceCap: return "片数到顶";
        case RejectReason::FallbackEmpty: return "回落到空池（留空）";
        case RejectReason::MissingStartJigsaw: return "起点 jigsaw 方块缺失";
        case RejectReason::Count: break;
    }
    return "?";
}

namespace {

// ── 装配状态 ──
// 每片两条盒子：real = 模板真实尺寸（落块/包围盒用），assembly = 碰撞用（可被 expansion hack 抬高）。
struct PieceState {
    jigsaw::Box real;
    jigsaw::Box assembly;
    int32_t     space      = 0;    // 本片所属可行空间
    int32_t     innerSpace = -1;   // 内部空间（懒创建：第一个嵌进来的子片才建）
};

struct Assembly {
    JigsawWorldgen const&   worldgen;
    JigsawTemplateSource&   source;
    jigsaw::PoolMetrics     metrics;
    jigsaw::CollisionWorld  collision;
    std::vector<jigsaw::JointSlot> frontier;
    std::vector<PieceState> pieces;
    uint64_t                seed       = 0;
    int                     depthLimit = 0;
    AssemblyOptions         options;

    Assembly(JigsawWorldgen const& worldgenIn, JigsawTemplateSource& sourceIn, uint64_t seedIn, int depthLimitIn,
             AssemblyOptions optionsIn)
        : worldgen(worldgenIn), source(sourceIn), metrics(worldgenIn, sourceIn), seed(seedIn),
          depthLimit(depthLimitIn), options(optionsIn) {
        frontier.reserve(size_t(kAssemblyFrontierCap));
        pieces.reserve(size_t(kAssemblyMaxPieces));
    }
};

// 一次候选落位的结果（世界坐标 + 旋转 + 用了哪个连接器）
struct Placement {
    int32_t x        = 0;
    int32_t y        = 0;
    int32_t z        = 0;
    int     rotation = 0;
    int     connector = 0;
};

// 根片的外包围盒：原版 max_distance_from_center 限定"任何片离根片不超过这个切比雪夫距离"。
jigsaw::Box rootBoundary(jigsaw::Box const& root, int maxDistance) {
    if (maxDistance <= 0) {
        return jigsaw::Box{root.minX - kUnboundedSpan, root.minY - kUnboundedSpan, root.minZ - kUnboundedSpan,
                           root.maxX + kUnboundedSpan, root.maxY + kUnboundedSpan, root.maxZ + kUnboundedSpan};
    }
    int32_t const cx = (root.minX + root.maxX) / 2;
    int32_t const cy = (root.minY + root.maxY) / 2;
    int32_t const cz = (root.minZ + root.maxZ) / 2;
    return jigsaw::Box{cx - maxDistance, cy - maxDistance, cz - maxDistance,
                       cx + maxDistance, cy + maxDistance, cz + maxDistance};
}

// 候选片按 use_expansion_hack 得到的装配盒（原版 JigsawPlacement 的 expanded_bb）
jigsaw::Box assemblyBoxFor(Assembly& a, JigsawTemplateView const& view, Placement const& place,
                           jigsaw::Box const& real) {
    if (!a.options.useExpansionHack) return real;
    int const expand =
        jigsaw::expansionHeight(a.metrics, view.sizeX, view.sizeY, view.sizeZ, view.connectors, view.connectorCount,
                                place.rotation);
    if (expand <= 0) return real;
    jigsaw::Box box = real;
    int const   height = std::max(expand + 1, int(real.maxY - real.minY) + 1);
    box.maxY           = real.minY + height - 1;
    return box;
}

// 名字/朝向匹配 + 平移：让子连接器贴到"父连接器出口那一格"
bool locateChild(JigsawTemplateView const& child, jigsaw::OpenJoint const& parent, Placement& out) {
    if (!jigsaw::matchConnector(child, parent, out.rotation, out.connector)) return false;
    int pdx = 0;
    int pdy = 0;
    int pdz = 0;
    jigsaw::facingVector(parent.facing, pdx, pdy, pdz);
    int32_t const targetX = parent.x + pdx;
    int32_t const targetY = parent.y + pdy;
    int32_t const targetZ = parent.z + pdz;
    TemplateConnector const& joint = child.connectors[out.connector];
    out.x = targetX - jigsaw::rotateLocalX(out.rotation, joint.x, joint.z, child.sizeX, child.sizeZ);
    out.y = targetY - joint.y;
    out.z = targetZ - jigsaw::rotateLocalZ(out.rotation, joint.x, joint.z, child.sizeX, child.sizeZ);
    return true;
}

// 碰撞判定 + 提交。返回 false = 这一片放不下（已按理由计数）。
bool placeCandidate(Assembly& a, AssemblyResult& out, jigsaw::JointSlot const& slot, Placement const& place,
                    JigsawTemplateView const& view, jigsaw::Candidate const& element) {
    jigsaw::Box const real     = jigsaw::boxFor(place.x, place.y, place.z, view.sizeX, view.sizeY, view.sizeZ,
                                                place.rotation);
    jigsaw::Box const assembly = assemblyBoxFor(a, view, place, real);
    size_t const      parentIndex    = size_t(slot.piece);
    jigsaw::Box const parentAssembly = a.pieces[parentIndex].assembly;
    int32_t const     parentSpace    = a.pieces[parentIndex].space;

    int pdx = 0;
    int pdy = 0;
    int pdz = 0;
    jigsaw::facingVector(slot.joint.facing, pdx, pdy, pdz);
    bool const inner = parentAssembly.contains(slot.joint.x + pdx, slot.joint.y + pdy, slot.joint.z + pdz);
    if (inner && a.pieces[parentIndex].innerSpace < 0)
        a.pieces[parentIndex].innerSpace = a.collision.createInner(parentAssembly);
    int const space = inner ? a.pieces[parentIndex].innerSpace : parentSpace;
    if (a.collision.collides(space, assembly)) {
        jigsaw::rejectOverlap(out, slot.joint.pool);
        return false;
    }
    a.collision.occupy(space, assembly);

    int const   depth = slot.joint.depth + 1;
    AssemblyPiece added;
    added.x        = place.x;
    added.y        = place.y;
    added.z        = place.z;
    added.rotation = int8_t(place.rotation);
    added.depth    = int16_t(depth);
    added.parent   = int16_t(slot.piece);
    added.expand   = int16_t(assembly.maxY - real.maxY);
    jigsaw::copyText(added.templatePath, sizeof(added.templatePath), element.location);
    out.pieces[out.count++] = added;
    out.maxDepth             = std::max<int>(out.maxDepth, depth);
    if (inner) ++out.innerPlacements;
    a.pieces.push_back(PieceState{real, assembly, space, -1});
    jigsaw::pushJoints(a.frontier, view, place.x, place.y, place.z, place.rotation, depth, place.connector,
               int32_t(a.pieces.size()) - 1, out);
    return true;
}

// 一个池"没装出来"的三种情形（决定要不要走 fallback，见 attachJoint）
enum class PoolOutcome : uint8_t {
    Placed = 0,       // 落下一片（成功）
    NoCandidates,     // 池里结构上没有可摆元素（feature/empty 池）
    AllUnreadable,    // 元素有，但一个 .bin 都读不出来
    NothingFit,       // 至少真试过一个可读元素，但没有一个放得下/对得上
};

// 确定性：挑谁仍只由 hash(seed, 序号) 决定；坏元素只是被跳过，不引入任何时间/地址因素。
PoolOutcome tryAttachFromPool(Assembly& a, AssemblyResult& out, jigsaw::JointSlot const& slot, size_t head,
                              VanillaPool const& pool) {
    jigsaw::Candidate candidates[kAssemblyMaxCandidates];
    int const         count = jigsaw::collectCandidates(pool, candidates, kAssemblyMaxCandidates);
    if (count <= 0) return PoolOutcome::NoCandidates;
    bool              unreadable[kAssemblyMaxCandidates] = {};
    int               live    = count;              // 还没被证实读不出的候选数
    int               attempt = 0;                  // 真正试过的次数（读不出的不算）
    int               seq     = int(head) * 8;      // 与旧实现的 hash 序列同源：head*8 + attempt
    uint64_t const    pickSeed = a.seed ^ uint64_t(slot.joint.depth + 1);
    while (attempt < kAssemblyTriesPerJoint && attempt < live) {
        int const index = jigsaw::pickWeightedIndex(candidates, count, pickSeed, seq++);
        if (index < 0) break;
        if (unreadable[index]) continue;   // 已证实读不出：不占预算，换下一个序列号
        JigsawTemplateView child;
        if (!a.source.load(candidates[index].location, child)) {
            unreadable[index] = true;
            --live;
            jigsaw::reject(out, RejectReason::TemplateUnreadable);
            continue;
        }
        ++attempt;
        Placement place;
        if (!locateChild(child, slot.joint, place)) {
            jigsaw::reject(out, RejectReason::NoConnector);
            continue;
        }
        if (placeCandidate(a, out, slot, place, child, candidates[index])) return PoolOutcome::Placed;
    }
    return live <= 0 ? PoolOutcome::AllUnreadable : PoolOutcome::NothingFit;
}

// 没装出来时该记哪个理由（纯诊断口径，不参与决策）
RejectReason reasonFor(PoolOutcome outcome) {
    switch (outcome) {
        case PoolOutcome::NoCandidates: return RejectReason::EmptyPool;
        case PoolOutcome::AllUnreadable: return RejectReason::FallbackEmpty;
        case PoolOutcome::NothingFit: return RejectReason::Attempts;
        case PoolOutcome::Placed: break;
    }
    return RejectReason::Attempts;
}

void attachJoint(Assembly& a, AssemblyResult& out, jigsaw::JointSlot const& slot, size_t head) {
    if (slot.joint.depth >= a.depthLimit) {
        jigsaw::reject(out, RejectReason::DepthLimit);
        return;
    }
    VanillaPool const* pool = findJigsawPool(a.worldgen, slot.joint.pool);
    if (!pool) {
        jigsaw::reject(out, RejectReason::NoPool);
        return;
    }
    PoolOutcome const outcome = tryAttachFromPool(a, out, slot, head, *pool);
    if (outcome == PoolOutcome::Placed) return;
    if (outcome == PoolOutcome::NothingFit) {
        jigsaw::reject(out, reasonFor(outcome));
        return;
    }
    if (!pool->fallback.empty() && !jigsaw::isEmptyPoolId(pool->fallback)) {
        if (VanillaPool const* fallback = findJigsawPool(a.worldgen, pool->fallback.c_str())) {
            PoolOutcome const viaFallback = tryAttachFromPool(a, out, slot, head, *fallback);
            if (viaFallback == PoolOutcome::Placed) return;
            jigsaw::reject(out, reasonFor(viaFallback));
            return;
        }
    }
    // fallback 是空池/不存在 ⇒ 原版语义：这个位置什么都不放，装配继续
    jigsaw::reject(out, reasonFor(outcome));
}

// 落起点片本身（尺寸/连接器已经读出来）。返回时 out.pieces[0] 已写好、连接器已入队。
void commitRoot(Assembly& a, AssemblyResult& out, char const* location, JigsawTemplateView const& view,
                int32_t originX, int32_t originY, int32_t originZ) {
    jigsaw::Box const rootBox = jigsaw::boxFor(originX, originY, originZ, view.sizeX, view.sizeY, view.sizeZ, 0);
    a.collision.addRoot(rootBoundary(rootBox, a.options.maxDistanceFromCenter), rootBox);

    AssemblyPiece piece;
    piece.x        = originX;
    piece.y        = originY;
    piece.z        = originZ;
    piece.rotation = 0;
    piece.depth    = 0;
    piece.parent   = -1;
    jigsaw::copyText(piece.templatePath, sizeof(piece.templatePath), location);
    out.pieces[out.count++] = piece;
    a.pieces.push_back(PieceState{rootBox, rootBox, 0, -1});
    jigsaw::pushJoints(a.frontier, view, originX, originY, originZ, 0, 0, -1, 0, out);
}

// 起点片：摆在原点、旋转 0（原版起点池的片不做 expansion hack，盒子就是模板尺寸）。
// 挑选顺序 = hash(seed, 0), hash(seed, 1) …（旧实现只试第 0 个）；读不出的元素不占预算。
// 只有该池与它的 fallback 一个候选都读不出时才返回 false —— 那才是"整座结构放弃"的唯一理由。
bool placeRoot(Assembly& a, char const* startPool, int32_t originX, int32_t originY, int32_t originZ,
               AssemblyResult& out) {
    VanillaPool const* pool = findJigsawPool(a.worldgen, startPool);
    for (int hop = 0; hop < 2 && pool; ++hop) {
        jigsaw::Candidate candidates[kAssemblyMaxCandidates];
        int const         count = jigsaw::collectCandidates(*pool, candidates, kAssemblyMaxCandidates);
        bool              unreadable[kAssemblyMaxCandidates] = {};
        int               live    = count;
        int               attempt = 0;
        int               seq     = 0;
        while (attempt < kAssemblyTriesPerJoint && attempt < live) {
            int const index = jigsaw::pickWeightedIndex(candidates, count, a.seed, seq++);
            if (index < 0) break;
            if (unreadable[index]) continue;   // 已证实读不出：不占预算，换下一个序列号
            JigsawTemplateView view;
            if (!a.source.load(candidates[index].location, view)) {
                unreadable[index] = true;
                --live;
                jigsaw::reject(out, RejectReason::TemplateUnreadable);
                continue;
            }
            ++attempt;
            int32_t offset[3] = {0, 0, 0};
            if (!jigsaw::rootAnchorOffset(view.connectors, view.connectorCount, a.options.startJigsawName, offset)) {
                // 原版：起点片找不到 start_jigsaw_name 指的方块 → 整座结构不生成（Optional.empty()）。
                // 绝不回落到最小角 —— 那会让整座结构安静地错位（古城 24 格）。
                jigsaw::reject(out, RejectReason::MissingStartJigsaw);
                logDebug("[struct] 起点 jigsaw 方块缺失 | 模板={} 期望 start_jigsaw_name={} → 整座不生成（不回落到最小角）",
                         candidates[index].location, a.options.startJigsawName);
                return false;
            }
            commitRoot(a, out, candidates[index].location, view, originX + offset[0], originY + offset[1],
                       originZ + offset[2]);
            return true;
        }
        // 起点池没得挑 → 沿它的 fallback 再试一跳
        if (pool->fallback.empty() || jigsaw::isEmptyPoolId(pool->fallback)) return false;
        pool = findJigsawPool(a.worldgen, pool->fallback.c_str());
    }
    return false;
}

void finishResult(Assembly const& a, AssemblyResult& out) {
    int32_t mn[3] = {a.pieces[0].real.minX, a.pieces[0].real.minY, a.pieces[0].real.minZ};
    int32_t mx[3] = {a.pieces[0].real.maxX, a.pieces[0].real.maxY, a.pieces[0].real.maxZ};
    for (PieceState const& piece : a.pieces) {
        mn[0] = std::min(mn[0], piece.real.minX);
        mn[1] = std::min(mn[1], piece.real.minY);
        mn[2] = std::min(mn[2], piece.real.minZ);
        mx[0] = std::max(mx[0], piece.real.maxX);
        mx[1] = std::max(mx[1], piece.real.maxY);
        mx[2] = std::max(mx[2], piece.real.maxZ);
    }
    for (int i = 0; i < 3; ++i) {
        out.bounds[i]     = mn[i];
        out.bounds[i + 3] = mx[i];
    }
    for (size_t i = 0; i < a.pieces.size(); ++i)
        for (size_t j = i + 1; j < a.pieces.size(); ++j)
            if (a.pieces[i].real.overlaps(a.pieces[j].real)) ++out.overlaps;
}

} // namespace

bool assembleJigsaw(char const* startPool, int32_t originX, int32_t originY, int32_t originZ, uint64_t seed,
                    int maxDepth, JigsawTemplateSource& source, AssemblyResult& out, AssemblyOptions options) {
    JigsawWorldgen const& worldgen = cachedJigsawPools();
    if (!worldgen.loaded) {
        out    = AssemblyResult{};
        out.ok = false;
        return false;
    }
    return assembleJigsaw(worldgen, startPool, originX, originY, originZ, seed, maxDepth, source, out, options);
}

bool assembleJigsaw(JigsawWorldgen const& worldgen, char const* startPool, int32_t originX, int32_t originY,
                    int32_t originZ, uint64_t seed, int maxDepth, JigsawTemplateSource& source,
                    AssemblyResult& out, AssemblyOptions options) {
    out = AssemblyResult{};
    if (!startPool || !worldgen.loaded) return false;
    int const depthLimit = std::min(maxDepth, kAssemblyMaxDepth);
    out.maxDepth         = 0;

    Assembly assembly(worldgen, source, seed, depthLimit, options);
    if (!placeRoot(assembly, startPool, originX, originY, originZ, out)) return false;

    for (size_t head = 0; head < assembly.frontier.size() && out.count < kAssemblyMaxPieces; ++head) {
        jigsaw::JointSlot const slot = assembly.frontier[head];   // 拷贝：attachJoint 会往 frontier 里追加
        attachJoint(assembly, out, slot, head);
    }
    if (out.count >= kAssemblyMaxPieces && assembly.frontier.size() > 0) jigsaw::reject(out, RejectReason::PieceCap);

    finishResult(assembly, out);
    out.ok = true;
    // 统计（§7.5 采样、logDebug）：这一轮装配问不到哪些模板、各几次 —— 决定要不要改转换器看这张表。
    detail::reportMissingTemplates();
    return true;
}

} // namespace rupina::structures
