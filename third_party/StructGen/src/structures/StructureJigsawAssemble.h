#pragma once

// 拼图第三步（S4）：递归装配 —— **只装不落**（落块是第四步）。

#include "structures/StructureCatalog.h"
#include "structures/StructureJigsaw.h"

#include <cstdint>

namespace rupina::structures {

// 装配出的一个 piece。坐标是模板**盒子最小角**的世界坐标（旋转后盒子）。
struct AssemblyPiece {
    int32_t x        = 0;
    int32_t y        = 0;
    int32_t z        = 0;
    int8_t  rotation = 0;   // 0..3（顺时针 90° 的倍数，与 StructureTemplate 的旋转同一套）
    int16_t depth    = 0;
    int16_t parent   = -1;   // 父片下标（-1 = 根片）：重叠只能发生在"父-子"之间，探针据此验收
    int16_t expand   = 0;    // use_expansion_hack 给本片装配盒加的高度（0 = 没扩；街道 2 格 → 13 格）
    char    templatePath[64] = {};   // "village/plains/houses/plains_small_house_1"
};

// 拒绝理由分类（S4-⑤）。为什么必须分类：只给一个 `rejected` 总数回答不了
// "35 条街道都落下了、房屋一片都进不来"这种问题 —— 每种理由的计数才指向根因。
enum class RejectReason : uint8_t {
    DepthLimit = 0,       // 连接器已到深度上限（原版 size），本分支到此为止
    NoPool,               // 连接器指向的池在 worldgen.json 里不存在
    EmptyPool,            // 池存在但没有可摆的元素（single/legacy/list）
    TemplateUnreadable,   // 选中的模板 .bin 读不出来
    NoConnector,          // 子模板没有能对接的连接器/旋转（名字或朝向对不上）
    Overlap,              // 包围盒与同一碰撞上下文里的片相交，或越出上下文边界
    OutsideParent,        // 嵌进父片的后代又跑出了父片的盒子（原版第三道闸）
    Attempts,             // 试满 kAssemblyTriesPerJoint 个候选仍没落下一片
    FrontierFull,         // 待对接队列满（丢弃的连接器）
    PieceCap,             // 片数到顶
    FallbackEmpty,        // 元素一个都读不出、fallback 又是 empty 池 → 这个位置留空，继续装配
    MissingStartJigsaw,   // 起点片里找不到 start_jigsaw_name 指的那个 jigsaw 方块 → 整座不生成（原版语义）
    Count
};

char const* rejectReasonName(RejectReason reason);

struct OverlapByPool {
    char pool[48] = {};
    int  count    = 0;
};
inline constexpr int kOverlapPoolSlots = 8;

struct AssemblyResult {
    AssemblyPiece pieces[96]{};   // 一个村庄中心通常 10~40 片；96 是上限
    int           count    = 0;
    int           maxDepth = 0;
    int           rejected = 0;   // 因重叠/无候选被放弃的对接尝试总次数（= 下面各项之和的一部分）
    int           deadEnds = 0;   // target=minecraft:empty 或池里没有可对接的连接器
    int           rejects[int(RejectReason::Count)] = {};   // 按理由分类的计数（诊断/验收）
    OverlapByPool overlapsByPool[kOverlapPoolSlots]{};      // 重叠拒绝按"想放什么池"归类
    int           overlapsByPoolUsed = 0;
    int           overlaps = 0;   // 实际相交的片对数（原版允许"内部嵌入"的父子相交）
    int           innerPlacements = 0;   // 走"内部嵌入"上下文落下的片数（村庄房屋靠它）
    // 包围盒（世界坐标闭区间）；空装配时全 0
    int32_t       bounds[6] = {0, 0, 0, 0, 0, 0};   // minX,minY,minZ,maxX,maxY,maxZ
    bool          ok        = false;
};

struct AssemblyOptions {
    bool useExpansionHack = false;
    // 原版 max_distance_from_center（格）：根片"外包围盒"的半径，超出即拒。0 = 不设距离门。
    int  maxDistanceFromCenter = 0;
    // 原版 start_jigsaw_name（古城 "minecraft:city_anchor"）：非空时把**该 jigsaw 方块**摆到起始位置，
    // 空 = 把模板最小角（min corner）摆到起始位置。模板里没有那个方块 → 整座不生成（不回落到最小角）。
    char const* startJigsawName = nullptr;
};

// 装配上限（具名，避免魔法数散落；也是"死循环保护"的三道闸之一）
inline constexpr int kAssemblyMaxPieces     = 96;   // 与 AssemblyResult::pieces 容量一致
inline constexpr int kAssemblyMaxDepth      = 7;    // Java 的 size 上限：村庄 6 / 前哨 7 / 试炼废墟 7
inline constexpr int kAssemblyFrontierCap   = 128;  // 待对接队列上限
inline constexpr int kAssemblyTriesPerJoint = 6;    // 每个连接器最多试几个候选模板
inline constexpr int kAssemblyMaxCandidates = 32;   // 单个池里最多看几个元素

// ── 模板源：装配引擎只认这个接口 ──
// 抽接口：生产从 packs/structures/*.bin 读，边界单测用**合成模板**（磁盘上没有那些坏数据），
// 同一份装配代码两侧都跑。
struct JigsawTemplateView {
    int                     sizeX = 0;
    int                     sizeY = 0;
    int                     sizeZ = 0;
    TemplateConnector const* connectors = nullptr;
    int                      connectorCount = 0;
};

class JigsawTemplateSource {
public:
    virtual ~JigsawTemplateSource() = default;
    // templatePath 形如 "village/plains/houses/plains_small_house_1"（不带命名空间）
    virtual bool load(char const* templatePath, JigsawTemplateView& out) = 0;
};

// 生产实现：从 packs/structures/<路径>.bin 读（走 StructureTemplate 的线程本地缓存）。
// 返回的对象引用线程本地存储，下一次 load 之前有效。
JigsawTemplateSource& packTemplateSource();

// 装配（核心）：池表由调用方给 —— 生产从 worldgen.json 来，单测用合成表。
// 返回 out.ok。失败只意味着"这个池装不出来"，调用方按"本候选不建"处理（H4）。
bool assembleJigsaw(JigsawWorldgen const& worldgen, char const* startPool, int32_t originX, int32_t originY,
                    int32_t originZ, uint64_t seed, int maxDepth, JigsawTemplateSource& source,
                    AssemblyResult& out, AssemblyOptions options = {});

// 生产便捷入口：池表从 packs/structures/worldgen.json 现读（失败即 false）
bool assembleJigsaw(char const* startPool, int32_t originX, int32_t originY, int32_t originZ, uint64_t seed,
                    int maxDepth, JigsawTemplateSource& source, AssemblyResult& out,
                    AssemblyOptions options = {});

// ── 第四步（S4-④）：装配 → 一个大计划（落块用）──
//
// 只看 spec.jigsawPool（空 → 返回 false，本函数不是"通用规划入口"：路由在 planFromAnchor）。
//   · 根片放在 spec 声明跨度盒的中心，地基高度 = anchor.groundY（刚性，与单件模板同一条规则）；
//   · 逐片按自己的 rotation 展开模板体素，全部写进**同一个** plan（去重由 plan 保证）；
//   · 容量不足时自动升到 kMaxPlanVoxelsLarge（村庄 5 万+ 体素，4096 差 12 倍）。
// 失败（池读不出 / 模板读不出 / 装不出任何一片）返回 false，调用方按"本候选不建"处理（H4）。
// 越界/溢出不在这里判：planFromAnchor 的 withinSpan 与 overflowed 是最后两道闸。
bool buildJigsawPlan(StructureSpec const& spec, StructureAnchor const& anchor, StructurePlan& out);

// 装配一个池需要的池索引（生产用 loadJigsawPools 的结果；单测可传自造表）
VanillaPool const* findJigsawPool(JigsawWorldgen const& worldgen, char const* poolId);

// 诊断：装配以来一共读了多少次模板（性能归因：每次 load 可能是一次读盘 + 解析）
int jigsawTemplateLoads();

// 拼图 final_state 补格统计（Java 的 jigsaw_replacement 处理器）：每个线程各自累计，
// 因为转换器把 jigsaw 方块过滤掉了，不补这一格墙上就是洞。applied = 真的写进计划的格数。
struct JigsawFinalStateStats {
    uint64_t applied  = 0;   // 补进计划的 final_state 格数（含同格后写覆盖）
    uint64_t filtered = 0;   // structure_void/jigsaw/structure_block：Java 语义就是不写
    uint64_t unmapped = 0;   // blockmap 里没有的名字 / 解析不出的串（跳过，不猜）
    uint64_t missing  = 0;   // 连接器 NBT 缺 final_state 字段
};
JigsawFinalStateStats jigsawFinalStateStats();
void                 resetJigsawFinalStateStats();

struct TemplateLootEntry;   // 见 StructureTemplate.h（这里只声明，避免结构层互相 include 成环）

int collectJigsawLoot(StructureSpec const& spec, StructureAnchor const& anchor, TemplateLootEntry* out, int cap);

// 模板路径 → 磁盘文件名（"igloo/top" → "igloo__top.bin"）。装配、落块、单件放置共用这一套规则。
void templatePathToFile(char const* templatePath, char* out, int cap);

} // namespace rupina::structures
