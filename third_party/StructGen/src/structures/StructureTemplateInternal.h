#pragma once

// 单件模板装配的内部共享声明（structures/ 内部头，不对外）。
//
// 拆分原因（R401，单文件 ≤400 行）：
//   StructureTemplate.cpp      族扫描 / 模板缓存 / 状态串表        —— "模板数据"
//   StructureTemplatePlace.cpp 挑选 / 旋转 / 写计划 / 读战利品表   —— "放置"
//
// 两个文件共享的只有"模板从哪来"和"坐标怎么转"，其余各管一头：
//   数据侧不认结构描述符；放置侧不认文件系统细节（除 templateFor 的读盘）。
#include "structures/StructureTemplate.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rupina::structures::detail {

inline constexpr char const* kSepInFile = "__";

struct LoadedTemplate {
    std::string path;
    NbtTemplate tpl;
    uint32_t    tick = 0;   // 最近一次使用（LRU 依据）
};

struct SharedIndex {
    bool                                  scanOk  = false;
    std::string                           packDir;   // 模板目录（空 = 目录不存在）
    std::map<std::string, TemplateFamily> families;  // std::map：遍历顺序确定
};

// 进程级只读索引。第一次调用触发那**唯一一次**目录扫描（失败也照常发布：scanOk=false）。
SharedIndex const& sharedIndex();

// 每线程的**可变**记忆：模板体 LRU + 状态串表。丢了重算得到逐位相同的结果，只影响命中率。
// 模板体与状态串表都是每线程：模板体共享要引入可变共享状态；状态串表的下标会写进 StructurePlan，
// 而计划缓存（structures/StructureCache）本身也是每线程的，三者必须站在同一条线程上，
// 否则 stateId 会在两个线程的表里错位。
struct TemplateStore {
    std::array<LoadedTemplate, kTemplateCacheSlots> cache{};
    uint32_t                        tick = 0;
    std::vector<std::string>        states;       // 下标 i ↔ stateId i+1
    std::map<std::string, uint16_t> stateIndex;
    uint64_t                        stateOverflow = 0;
};

TemplateStore& store();

// "shipwreck/" → family="shipwreck/", tail=""；"igloo/top" → family="igloo/", tail="top"
void splitPrefix(std::string_view path, std::string_view& family, std::string_view& tail);

// 族查找（只读索引，第一次问到时触发那一遍扫描）；族不存在返回 nullptr
TemplateFamily const* familyOf(std::string_view prefix);

// 某条模板路径在族里允许的候选文件（已排序）。tail 为空 = 整族；否则只有那一个变体。
std::vector<std::string const*> candidateFiles(std::string_view templatePath, TemplateFamily const& family,
                                               std::string& onlyName);

// 取模板（命中线程本地缓存直接用；未命中读盘 + 解析，替换最久未用的槽位）
NbtTemplate const* templateFor(std::string const& path);

// —— 放置侧的坐标变换（放在这里是为了让两个 .cpp 都能用，只有 Place.cpp 会调用）——
struct Rotated {
    int w = 0;
    int d = 0;
};

int     rotateX(int rotation, int tx, int tz, int sizeX, int sizeZ);
int     rotateZ(int rotation, int tx, int tz, int sizeX, int sizeZ);
Rotated rotatedSize(int rotation, int sizeX, int sizeZ);

// 一次装配的全部决策（挑选 + 朝向 + 原点）。buildTemplatePlan 与 collectTemplateLoot 共用，
// 保证"方块写在哪"和"箱子利品补在哪"是同一套坐标（抄一份必然漂移）。
struct Placement {
    NbtTemplate const* tpl   = nullptr;
    int                rot   = 0;
    int                offX  = 0;   // 模板盒原点相对锚点区块角的偏移（格）
    int                offZ  = 0;
    int                baseY = 0;   // 模板 ty=0 对应的世界 y
};

// 挑选模板 + 朝向 + 原点。失败返回 false（族不存在 / 模板读不出 / 变体缺失）。
bool resolvePlacement(StructureSpec const& spec, StructureAnchor const& anchor, Placement& out);

} // namespace rupina::structures::detail
