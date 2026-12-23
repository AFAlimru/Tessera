// 双格式结构包加载器：包遍历（Java 数据包 / Bedrock 行为包）与三段解析编排。
//
// 三段顺序（为什么）：template_pool → structure（借 start_pool 找模板）→ structure_set（放置规则回填）。
// 名字空间先全部收齐再回填，所以"结构在 A 命名空间、结构集在 B 命名空间"也能对上。
#include "structures/StructurePackLoaderInternal.h"

#include "structures/Log.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace rupina::structures::detail {
namespace {

constexpr int kMaxSpanChunks = 8;    // 与 validateStructureDef 的 spanX/spanZ 上限同源
constexpr int kChunkEdge     = 16;   // 区块边长（格）；structures/ 层自带，不引 mc/

// "ns:path" → 包内相对路径。Java 在 data/<ns>/structure/，Bedrock 在 structures/（单复数不同）。
std::string templateRelativePath(std::string const& id, bool java) {
    auto const colon = id.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= id.size()) return {};
    std::string const ns   = id.substr(0, colon);
    std::string const path = id.substr(colon + 1);
    if (java) return "data/" + ns + "/structure/" + path + ".nbt";
    return "structures/" + path + ".nbt";
}

// 模板尺寸（格）→ 覆盖区块数。Java 原版最大的单件模板 30×24×48（docs/internal/STRUCTURES.md §2.1.2 ⑤）。
int spanOf(int32_t blocks) {
    int const chunks = (blocks + kChunkEdge - 1) / kChunkEdge;
    return std::clamp(chunks, 1, kMaxSpanChunks);
}

// 模板引用 → 实际 .nbt。成功写 kind/templatePath/spanX/spanZ；失败只记一条（不放弃整条 def）。
void resolveTemplate(PackCtx& ctx, StructureDef& def, bool java) {
    if (def.templatePath.empty()) {
        pushIssue(ctx.out->stats, def.id, "start_pool", "模板池或模板 id", "字段缺省（结构无模板引用）");
        return;
    }
    std::string ref  = def.templatePath;
    auto const  pool = ctx.pools.find(ref);
    if (pool != ctx.pools.end()) ref = pool->second.firstTemplate;
    if (ref.empty()) {
        pushIssue(ctx.out->stats, def.id, "start_pool", "池里有带 location 的元素", "池为空或元素均无 location");
        return;
    }
    std::string const rel = templateRelativePath(ref, java);
    if (rel.empty()) {
        pushIssue(ctx.out->stats, def.id, "start_pool", "ns:path 形式的模板 id", ref);
        return;
    }
    NbtTemplate const tpl = loadStructureTemplate(ctx.root / Path(rel));
    if (!tpl.ok) {
        ++ctx.out->stats.templatesFailed;
        pushIssue(ctx.out->stats, rel, "模板", "可解析的 .nbt", tpl.error);
        return;
    }
    ++ctx.out->stats.templatesFound;
    ctx.out->stats.templateVoxels += static_cast<long long>(tpl.voxels.size());
    def.kind         = TemplateKind::NbtFile;
    def.templatePath = rel;
    def.spanX        = spanOf(tpl.size[0]);
    def.spanZ        = spanOf(tpl.size[2]);
    logInfo("[struct] 模板就位 | 结构={} 模板={} 尺寸={}x{}x{} 体素={}", def.id, rel, tpl.size[0], tpl.size[1],
            tpl.size[2], tpl.voxels.size());
}

// 结构集 → 结构。同一个结构被多个集引用时取第一个（集按文件名排序），其余记账。
void applySets(PackCtx& ctx, std::vector<SetInfo> const& sets, std::vector<StructureDef>& defs) {
    std::vector<std::string> placed;
    for (SetInfo const& set : sets) {
        for (auto const& [id, weight] : set.items) {
            auto def = std::find_if(defs.begin(), defs.end(), [&](StructureDef const& d) { return d.id == id; });
            if (def == defs.end()) {
                pushIssue(ctx.out->stats, id, "structure_set.items", "同一包内存在的结构", "引用的结构找不到");
                continue;
            }
            if (std::find(placed.begin(), placed.end(), id) != placed.end()) {
                pushIssue(ctx.out->stats, id, "structure_set", "只被一个结构集引用", "多个结构集引用，取第一个");
                continue;
            }
            placed.push_back(id);
            (void)weight;   // 权重是 S4（多结构集/拼图选取）的输入；S1 只解析不消费
            if (set.spacing > 0) def->spacing = set.spacing;
            if (set.separation > 0) def->separation = set.separation;
            if (set.frequency >= 0.0) def->rarity = rarityFromFrequency(set.frequency);
            if (set.spacing <= 0 || set.separation <= 0)
                pushIssue(ctx.out->stats, id, "placement.spacing", "spacing/separation > 0",
                          "缺省或非正数，保留默认 " + std::to_string(def->spacing) + "/" +
                              std::to_string(def->separation));
        }
    }
}

void poolKeys(std::string const& rel, std::vector<std::string>& keys) {
    constexpr std::string_view kJavaTag    = "/worldgen/template_pool/";
    constexpr std::string_view kBedrockTag = "worldgen/template_pools/";
    auto const                 stripExt    = [](std::string path) {
        if (path.size() > 5 && path.compare(path.size() - 5, 5, ".json") == 0) path.resize(path.size() - 5);
        return path;
    };
    if (auto const pos = rel.find(kJavaTag); pos != std::string::npos) {
        std::string const head    = rel.substr(0, pos);   // "data/<ns>"
        auto const        slash   = head.rfind('/');
        std::string const ns      = slash == std::string::npos ? head : head.substr(slash + 1);
        std::string const path    = stripExt(rel.substr(pos + kJavaTag.size()));
        keys.push_back(ns + ":" + path);
        keys.push_back(path);
    } else if (auto const pos = rel.rfind(kBedrockTag); pos != std::string::npos) {
        keys.push_back(stripExt(rel.substr(pos + kBedrockTag.size())));
    }
}

// 池先解析，结构才能按 start_pool 找到模板
template <typename ParseFn>
void collectPools(PackCtx& ctx, Path const& dir, ParseFn parse) {
    for (Path const& file : jsonFiles(dir)) {
        Json root;
        if (!readJsonFile(ctx, file, root)) continue;
        std::string const rel = relOf(ctx, file);
        PoolInfo          info;
        if (!parse(ctx, root, rel, info)) continue;
        std::vector<std::string> keys;
        poolKeys(rel, keys);
        if (!info.identifier.empty()) keys.push_back(info.identifier);
        for (std::string const& key : keys) ctx.pools[key] = info;
        ++ctx.out->stats.templatePools;
    }
}

int countProcessors(PackCtx& ctx, Path const& dir, int (*countFn)(PackCtx&, Json const&, std::string const&)) {
    int total = 0;
    for (Path const& file : jsonFiles(dir)) {
        Json root;
        if (!readJsonFile(ctx, file, root)) continue;
        total += countFn(ctx, root, relOf(ctx, file));
    }
    return total;
}

// 校验 + 计数 + 移交。校验不过的条目跳过并记账（任务门限：数值非法 → 跳过）
void finalize(PackCtx& ctx, std::vector<StructureDef>& defs) {
    for (StructureDef& def : defs) {
        if (char const* reason = validateStructureDef(def)) {
            ++ctx.out->stats.skipped;
            pushIssue(ctx.out->stats, def.id, "结构定义", "通过数值校验", reason);
            continue;
        }
        ctx.out->defs.push_back(std::move(def));
        ++ctx.out->stats.defs;
    }
}

// 单包异常护栏：任何一包把异常抛出来都只降级这一包（H4：不杀进程）
template <typename Fn>
void guarded(PackLoad& out, std::string const& pack, Fn fn) {
    try {
        fn();
    } catch (std::exception const& e) {
        pushIssue(out.stats, pack, "包", "解析过程不抛异常", e.what());
    }
}

// —— Java：pack.mcmeta 的 pack.pack_format（格式版本）——
bool readJavaPackMeta(PackCtx& ctx) {
    Json root;
    if (!readJsonFile(ctx, ctx.root / "pack.mcmeta", root)) {
        pushIssue(ctx.out->stats, ctx.pack, "pack.mcmeta", "Java 数据包清单", "缺失（跳过该目录）");
        return false;
    }
    Json const* pack = child(root, "pack");
    int         format = 0;
    std::string why;
    if (!pack || !tryInt(*pack, "pack_format", format, why, true) || format <= 0) {
        pushIssue(ctx.out->stats, ctx.pack, "pack.pack_format", "正整数（格式版本）",
                  pack ? (why.empty() ? std::to_string(format) : why) : "pack 对象缺失");
        return false;
    }
    logInfo("[struct] Java 数据包 | 包={} pack_format={}", ctx.pack, format);
    return true;
}

// —— Bedrock：manifest.json（header.uuid / modules[].type=data）——
bool readBedrockManifest(PackCtx& ctx) {
    Json root;
    if (!readJsonFile(ctx, ctx.root / "manifest.json", root)) {
        pushIssue(ctx.out->stats, ctx.pack, "manifest.json", "Bedrock 行为包清单", "缺失（跳过该目录）");
        return false;
    }
    Json const* header = child(root, "header");
    std::string uuid;
    std::string why;
    if (!header || !tryString(*header, "uuid", uuid, why, true) || uuid.empty()) {
        pushIssue(ctx.out->stats, ctx.pack, "header.uuid", "UUID 字符串",
                  header ? (why.empty() ? "空串" : why) : "header 对象缺失");
        return false;
    }
    auto const modules = root.find("modules");
    bool       dataModule = false;
    if (modules != root.end() && modules->is_array()) {
        for (auto const& module : *modules) {
            std::string type;
            if (tryString(module, "type", type, why) && type == "data") dataModule = true;
        }
    }
    if (!dataModule) {
        pushIssue(ctx.out->stats, ctx.pack, "modules[].type", "至少一个 data 模块", "没有 data 模块");
        return false;
    }
    logInfo("[struct] Bedrock 行为包 | 包={} uuid={}", ctx.pack, uuid);
    return true;
}

} // namespace

void loadJavaPack(Path const& base, PackLoad& out) {
    PackCtx ctx{base, base.filename().string(), "java", &out, {}};
    if (!readJavaPackMeta(ctx)) return;
    ++out.stats.javaPacks;

    std::vector<Path>         namespaces = subDirs(base / "data");
    std::vector<StructureDef> defs;
    for (Path const& ns : namespaces) {
        Path const        wg     = ns / "worldgen";
        std::string const nsName = ns.filename().string();
        collectPools(ctx, wg / "template_pool", parseJavaPool);
        out.stats.processors += countProcessors(ctx, wg / "processor_list", javaProcessorCount);
        Path const structDir = wg / "structure";
        for (Path const& file : jsonFiles(structDir)) {
            Json root;
            if (!readJsonFile(ctx, file, root)) continue;
            StructureDef def;
            if (!parseJavaStructure(ctx, root, relOf(ctx, file), def)) continue;
            std::string const stem =
                std::filesystem::relative(file, structDir).replace_extension().generic_string();
            def.id           = nsName + ":" + stem;
            def.sourcePack   = ctx.pack;
            def.sourceFormat = ctx.format;
            ++out.stats.structureJson;
            defs.push_back(std::move(def));
        }
    }
    std::vector<SetInfo> sets;
    for (Path const& ns : namespaces) {
        for (Path const& file : jsonFiles(ns / "worldgen" / "structure_set")) {
            Json root;
            if (!readJsonFile(ctx, file, root)) continue;
            SetInfo info;
            if (!parseJavaSet(ctx, root, relOf(ctx, file), info)) continue;
            ++out.stats.structureSets;
            sets.push_back(std::move(info));
        }
    }
    applySets(ctx, sets, defs);
    for (StructureDef& def : defs) resolveTemplate(ctx, def, /*java=*/true);
    finalize(ctx, defs);
}

void loadBedrockPack(Path const& base, PackLoad& out) {
    PackCtx ctx{base, base.filename().string(), "bedrock", &out, {}};
    if (!readBedrockManifest(ctx)) return;
    ++out.stats.bedrockPacks;

    Path const wg = base / "worldgen";
    collectPools(ctx, wg / "template_pools", parseBedrockPool);
    out.stats.processors += countProcessors(ctx, wg / "processors", bedrockProcessorCount);

    std::vector<StructureDef> defs;
    for (Path const& file : jsonFiles(wg / "structures")) {
        Json root;
        if (!readJsonFile(ctx, file, root)) continue;
        StructureDef def;
        if (!parseBedrockStructure(ctx, root, relOf(ctx, file), def)) continue;
        if (def.id.empty()) {
            pushIssue(ctx.out->stats, relOf(ctx, file), "description.identifier", "namespace:name", "缺失");
            continue;
        }
        def.sourcePack   = ctx.pack;
        def.sourceFormat = ctx.format;
        ++out.stats.structureJson;
        defs.push_back(std::move(def));
    }
    std::vector<SetInfo> sets;
    for (Path const& file : jsonFiles(wg / "structure_sets")) {
        Json root;
        if (!readJsonFile(ctx, file, root)) continue;
        SetInfo info;
        if (!parseBedrockSet(ctx, root, relOf(ctx, file), info)) continue;
        ++out.stats.structureSets;
        sets.push_back(std::move(info));
    }
    applySets(ctx, sets, defs);
    for (StructureDef& def : defs) resolveTemplate(ctx, def, /*java=*/false);
    finalize(ctx, defs);
}

} // namespace rupina::structures::detail

namespace rupina::structures {

PackLoad loadStructurePacks(std::filesystem::path const& packsRoot) {
    PackLoad out;
    for (auto const& dir : detail::subDirs(packsRoot / "datapacks")) {
        ++out.stats.packsScanned;
        detail::guarded(out, dir.filename().string(), [&] { detail::loadJavaPack(dir, out); });
    }
    for (auto const& dir : detail::subDirs(packsRoot / "behavior_packs")) {
        ++out.stats.packsScanned;
        detail::guarded(out, dir.filename().string(), [&] { detail::loadBedrockPack(dir, out); });
    }
    if (out.stats.packsScanned == 0)
        detail::pushIssue(out.stats, packsRoot.generic_string(), "目录", "datapacks/ 或 behavior_packs/ 的子目录",
                          "一个都没有（空包目录）");
    out.message = "包=" + std::to_string(out.stats.javaPacks) + "java/" +
                  std::to_string(out.stats.bedrockPacks) + "bedrock 结构=" + std::to_string(out.stats.defs) +
                  " 模板=" + std::to_string(out.stats.templatesFound) + "/失败" +
                  std::to_string(out.stats.templatesFailed) + " 未知字段=" +
                  std::to_string(out.stats.unknownFields) + " 跳过=" + std::to_string(out.stats.skipped) +
                  " issue=" + std::to_string(out.stats.issueCount);
    logInfo("[struct] 数据包扫描完成 | {}", out.message);
    return out;
}

} // namespace rupina::structures
