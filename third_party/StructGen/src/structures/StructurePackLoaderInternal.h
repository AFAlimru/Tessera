#pragma once

// 双格式结构包解析的内部共享声明（structures/ 内部头，不对外）。
//
// 拆分原因（R401，单文件 ≤400 行）：
//   StructurePackLoader.cpp         扫描 / 编排 / 模板解析（本层只碰文件系统）
//   StructurePackLoaderFormats.cpp  Java 与 Bedrock 的 JSON 字段折算（只碰 Json 对象）
//
// 解析顺序（为什么 pools/sets 要先于 structures）：
//   结构与结构集是"多对多"：一个 structure JSON 只描述结构本体，spacing/separation 在
//   structure_set 里，而 jigsaw 的模板要经 start_pool → 池元素 location 才能找到。
//   所以每个包按 pools → sets → structures 三段解析，最后把 sets 的放置规则回填到结构上。

#include "structures/StructurePackLoader.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rupina::structures::detail {

using Json = nlohmann::json;
using Path = std::filesystem::path;

// 模板池的轻量索引。S1 只回答"start_pool 指向的第一个模板是什么"；
// 完整的元素/权重/连接器表是 S4（拼图引擎）的事。
struct PoolInfo {
    std::string identifier;      // description.identifier（Bedrock 才有；Java 池没有 description）
    std::string firstTemplate;   // 第一个带 location 的元素（"ns:path"）；空 = 没有可用模板
    std::string fallback;
    int         elements    = 0;
    int         unsupported = 0;   // feature/empty/list_pool_element 的个数（S4 才支持）
};

// 结构集索引（放置规则）。frequency < 0 = 字段缺省（Java 19/20 个 random_spread 都没有）。
struct SetInfo {
    std::vector<std::pair<std::string, int>> items;   // (结构 id, weight)
    int    spacing    = 0;
    int    separation = 0;
    double frequency  = -1.0;
};

// 单包解析上下文
struct PackCtx {
    Path        root;              // 包根目录
    std::string pack;              // 包目录名（写进 StructureDef::sourcePack）
    std::string format;            // "java" / "bedrock"
    PackLoad*   out = nullptr;     // defs 与 stats 都写这里
    std::map<std::string, PoolInfo> pools;   // 池 id → 摘要（std::map：顺序确定）
};

// 记一条降级记录（同时打一行中文日志）。超出容量只累加 issueOverflow，不覆盖已有记录。
void pushIssue(PackStats& stats, std::string const& file, char const* field, char const* expect,
               std::string const& actual);

// 把 obj 里不在 known 中的键记成"未知字段"（S1 只记账，S2+ 再逐个消费）。
void noteUnknownKeys(PackCtx& ctx, std::string const& file, Json const& obj,
                     std::initializer_list<std::string_view> known);

// 文件系统小工具（全部容错：不存在/不是目录 → 空结果，不抛）
bool              readJsonFile(PackCtx& ctx, Path const& path, Json& out);
bool              readTextFile(Path const& path, std::string& out);
std::string       relOf(PackCtx const& ctx, Path const& path);   // 包根相对路径（"/" 分隔）
std::vector<Path> subDirs(Path const& dir);
std::vector<Path> jsonFiles(Path const& dir);

// JSON 只读访问（不抛异常）。返回 false = 类型不符或必填缺失，why 里是中文原因；
// 键缺省且非必填时返回 true 且不改 out。不要用 nlohmann 的 value()：类型不符会抛。
Json const* child(Json const& obj, std::string_view key);   // 子对象；不存在/非对象 → nullptr
bool        tryInt(Json const& obj, std::string_view key, int& out, std::string& why, bool required = false);
bool        tryDouble(Json const& obj, std::string_view key, double& out, std::string& why, bool required = false);
bool        tryString(Json const& obj, std::string_view key, std::string& out, std::string& why,
                      bool required = false);
bool        tryBool(Json const& obj, std::string_view key, bool& out, std::string& why, bool required = false);

// 包遍历（两个都不抛异常出函数）
void loadJavaPack(Path const& packRoot, PackLoad& out);
void loadBedrockPack(Path const& packRoot, PackLoad& out);

// —— Java（data/<ns>/worldgen/…）——
bool parseJavaStructure(PackCtx& ctx, Json const& root, std::string const& rel, StructureDef& out);
bool parseJavaSet(PackCtx& ctx, Json const& root, std::string const& rel, SetInfo& out);
bool parseJavaPool(PackCtx& ctx, Json const& root, std::string const& rel, PoolInfo& out);
int  javaProcessorCount(PackCtx& ctx, Json const& root, std::string const& rel);

// —— Bedrock（worldgen/…，顶层多一层 "minecraft:xxx"）——
bool parseBedrockStructure(PackCtx& ctx, Json const& root, std::string const& rel, StructureDef& out);
bool parseBedrockSet(PackCtx& ctx, Json const& root, std::string const& rel, SetInfo& out);
bool parseBedrockPool(PackCtx& ctx, Json const& root, std::string const& rel, PoolInfo& out);
int  bedrockProcessorCount(PackCtx& ctx, Json const& root, std::string const& rel);

} // namespace rupina::structures::detail
