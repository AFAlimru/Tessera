#pragma once

// 结构数据包加载器（S1）：Java 数据包与 Bedrock 行为包都折算成同一个 StructureDef。

#include "structures/NbtTemplate.h"
#include "structures/StructureDef.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rupina::structures {

// 一条降级 / 未知字段记录。字段分开存（不拼日志串）：探针可直接读，日志按中文一行打印。
struct PackIssue {
    char file[96]   = {};   // 相对包根的路径（或包名）
    char field[32]  = {};   // 字段路径（"worldgen/structure/x.json:type"）
    char expect[48] = {};   // 期望什么
    char actual[96] = {};   // 实际什么
};

struct PackStats {
    int       packsScanned   = 0;   // 扫过的目录数（含被跳过的）
    int       javaPacks      = 0;   // 有效 Java 数据包数（有 pack.mcmeta）
    int       bedrockPacks   = 0;   // 有效 Bedrock 行为包数（有 manifest.json）
    int       structureJson  = 0;   // 成功解析的结构 JSON 数
    int       structureSets  = 0;   // 结构集 JSON 数
    int       templatePools  = 0;   // 模板池 JSON 数
    int       processors     = 0;   // 处理器 JSON 数
    int       unknownFields  = 0;   // 记下来的未知字段条数（去重前）
    int       templatesFound = 0;   // 找到并成功读出的 .nbt
    int       templatesFailed = 0;  // 找到但读不出的 .nbt
    long long templateVoxels = 0;   // 读出的模板体素合计（诊断用）
    int       defs           = 0;   // 产出的 StructureDef 数
    int       skipped        = 0;   // 校验不过 / 缺 id 被跳过的结构数
    int       issueCount     = 0;   // 已记录的 issue 数（上限 48）
    int       issueOverflow  = 0;   // 超出上限被丢弃的 issue 数（必须 > 0 时才提示"没记全"）
    std::array<PackIssue, 48> issues{};
};

struct PackLoad {
    std::vector<StructureDef> defs;
    PackStats                 stats;
    std::string               message;   // 一句话总结（进日志 / 探针输出）
};

// 扫描 packsRoot/datapacks 与 packsRoot/behavior_packs。两者都不存在也返回空表 + 记录，不崩。
PackLoad loadStructurePacks(std::filesystem::path const& packsRoot);

// 单条模板解析（探针与真机共用同一入口，避免两处口径）：path → NbtTemplate。
// 失败时 tpl.ok=false 且 tpl.error 填好（loadNbt 已保证）。
NbtTemplate loadStructureTemplate(std::filesystem::path const& path);

} // namespace rupina::structures
