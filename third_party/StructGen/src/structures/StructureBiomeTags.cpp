// 群系标签表的加载与查询（A：biomes 标签展开）。
//
// 输入是 tools/gen_biome_tags.py 的产物（packs/structures/biome_tags.json），格式由我们自己定：
//   tags[<tag>] = {java:[...], ours:[...], dimension:"overworld"|"nether"|"end"}
// `ours` 是我们 BiomeId 的名字 —— 名字 → 枚举用 biomeFromName（与 data/trees.json 同一个入口，
// 那张表是 Rupina features/Climate.h 的自包含拷贝（库不能反向 include 上位项目）：
// **枚举顺序就是 biome_tags.json 的 bits 位序号**，两份拷贝由 Rupina 的 nbt_probe
// 「群系表同源」一节逐 id 对拍 —— 任何一边改了顺序，探针立刻红。
//
// 加载纪律（H4）：文件缺失 / JSON 坏 / version 不符 → loaded=false + 一句中文原因；
// 单条认不出（群系名不在 BiomeId 里）→ 跳过该群系并计数，其余照常；整张表 0 条 → loaded=false。
#include "structures/StructureBiomeTags.h"

#include "structures/Log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <fstream>
#include <map>
#include <sstream>

#include "structures/BiomeIds.h"

namespace rupina::structures {
namespace {

using Json = nlohmann::json;

constexpr int kBiomeTagsVersion = 1;   // biome_tags.json 的格式版本（不兼容变更时 +1）

bool readText(std::filesystem::path const& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

StructureDim parseDim(std::string_view text) {
    if (text == "nether") return StructureDim::Nether;
    if (text == "end") return StructureDim::End;
    return StructureDim::Overworld;   // 没写/认不出：主世界（真实数据必带这一栏，探针会查）
}

// 一条标签：优先用 `bits`（整数位图，位序号 = BiomeId 的 enum 顺序），没有才退回名字解析。
//
// 为什么以 bits 为准：群系名有两种写法（枚举名 `DeepDark` / 存储名 `deep_dark`），
// 任何一侧写错都会**静默**变成"这个群系不存在"→ 整条结构消失。整数位图没有名字，错不了。
// 名字（ours）只用来做一致性校验与报告：条数与 popcount 不符 → 这条不信（H4：不猜）。
bool buildEntry(std::string const& tag, Json const& body, BiomeTagEntry& out, int& skipped) {
    if (!body.is_object()) return false;
    out.tag       = tag;
    out.dimension = parseDim(body.value("dimension", std::string("overworld")));
    out.javaBiomes = int(body.value("java", 0));
    out.ourBiomes  = int(body.value("ours", 0));

    auto const bits = body.find("bits");
    if (bits == body.end() || !bits->is_number_unsigned()) {
        skipped += 1;
        logInfo("[struct] 群系标签缺 bits | tag={}（跑 python tools/gen_biome_tags.py 重新生成）", tag);
        return false;
    }
    out.mask = bits->get<uint64_t>();
    int const popped = int(std::popcount(out.mask));
    if (popped != out.ourBiomes) {
        skipped += 1;
        logInfo("[struct] 群系标签自相矛盾 | tag={} bits 里 {} 位 vs ours 说 {} 条（整条不信）", tag, popped,
                out.ourBiomes);
        return false;
    }
    for (uint8_t bit = 0; bit < uint8_t(BiomeId::Count) && bit < 64; ++bit)
        if ((out.mask >> bit) & 1u) out.biomeNames.emplace_back(biomeName(BiomeId(bit)));
    return true;
}

} // namespace

std::string_view normalizeTag(std::string_view raw) {
    return (!raw.empty() && raw.front() == '#') ? raw.substr(1) : raw;
}

char const* structureDimName(StructureDim dim) {
    switch (dim) {
        case StructureDim::Overworld: return "overworld";
        case StructureDim::Nether: return "nether";
        case StructureDim::End: return "end";
    }
    return "overworld";
}

BiomeTagEntry const* BiomeTagTable::find(std::string_view tag) const {
    std::string_view const key = normalizeTag(tag);
    for (BiomeTagEntry const& entry : entries)
        if (entry.tag == key) return &entry;
    return nullptr;
}

std::vector<std::string> biomeMaskNames(BiomeMask mask) {
    std::vector<std::string> out;
    for (uint8_t bit = 0; bit < 64; ++bit) {
        if (bit >= uint8_t(BiomeId::Count)) break;
        if ((mask >> bit) & 1u) out.emplace_back(biomeName(BiomeId(bit)));
    }
    return out;
}

BiomeTagTable loadBiomeTags(std::filesystem::path const& path) {
    BiomeTagTable table;
    if (path.empty()) {
        table.message = "未找到 biome_tags.json（群系标签不展开 → 只保留不限群系的定义）";
        return table;
    }
    table.source = path.generic_string();
    std::string text;
    if (!readText(path, text)) {
        table.message = table.source + " 读不出来";
        return table;
    }
    Json root;
    try {
        root = Json::parse(text);
    } catch (std::exception const& e) {
        table.message = table.source + " JSON 解析失败：" + e.what();
        return table;
    }
    int version = 0;
    if (!root.is_object() || !root.contains("version") || !root["version"].is_number_integer()) {
        table.message = table.source + " 缺 version（不认识这份映射表）";
        return table;
    }
    version = root["version"].get<int>();
    if (version != kBiomeTagsVersion) {
        table.message = table.source + " version 不支持：期望 " + std::to_string(kBiomeTagsVersion) +
                        "，实际 " + std::to_string(version);
        return table;
    }
    auto const tags = root.find("tags");
    if (tags == root.end() || !tags->is_object() || tags->empty()) {
        table.message = table.source + " 缺 tags 对象（或为空）";
        return table;
    }

    int skipped = 0;
    std::map<std::string, Json> sorted;   // 排序后再入库：遍历顺序不参与任何输出
    for (auto const& item : tags->items()) sorted.emplace(item.key(), item.value());
    for (auto const& [tag, body] : sorted) {
        BiomeTagEntry entry;
        if (!buildEntry(tag, body, entry, skipped)) {
            logInfo("[struct] 群系标签跳过 | tag={}（缺 ours 数组或不是对象）", tag);
            continue;
        }
        table.entries.push_back(std::move(entry));
    }
    if (table.entries.empty()) {
        table.message = table.source + " 没有一条可用标签";
        return table;
    }
    table.loaded  = true;
    table.message = "群系标签=" + std::to_string(table.entries.size()) + " 认不出的群系名=" +
                    std::to_string(skipped);
    return table;
}

std::string findBiomeTagsPath() {
    constexpr char const* kCandidates[] = {"mods/Rupina/packs/structures/biome_tags.json",
                                           "packs/structures/biome_tags.json"};
    std::error_code ec;
    for (char const* candidate : kCandidates)
        if (std::filesystem::is_regular_file(std::filesystem::path(candidate), ec)) return candidate;
    return {};
}

BiomeTagTable const& biomeTagTable() {
    static BiomeTagTable const kTable = [] {
        BiomeTagTable table = loadBiomeTags(findBiomeTagsPath());
        if (!table.loaded) {
            logInfo("[struct] 群系标签不可用 | {}（写 tool：python tools/gen_biome_tags.py --jar <jar>）",
                    table.message);
        } else {
            logInfo("[struct] 群系标签 | {}", table.message);
        }
        return table;
    }();
    return kTable;
}

} // namespace rupina::structures
