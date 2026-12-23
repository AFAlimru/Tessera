// 原版结构定义（S3）的 JSON 解析：worldgen.json → VanillaSet / VanillaStructure。
//
// 原版定义来自 worldgen.json 而不是 packs/datapacks/：原版数据在用户自己的 jar 里，
// tools/nbt2pack.py 把它转存成 worldgen.json（与 1202 个 .bin 模板同源、同一份 sha256，
// 见 packs/structures/SOURCE.md）；用户数据包那条线走 StructurePackLoader，两者产出同一个
// StructureDef —— 本文件只管**原版**那一份。
//
// 本文件只做"读数据"：不认识任何生成/落位规则。折叠成 StructureDef 在 StructureVanillaDefs.cpp。
//
// A/B（2026-11-23）起不再有"维度白名单"：`biomes` 标签怎么展开、结构属于哪个维度，
// 全在 StructureBiomeTags（数据驱动）。本文件只把原文字段原样读进来。
#include "structures/StructureVanilla.h"

#include "structures/Log.h"
#include "structures/StartHeightJson.h"   // start_height 的三种写法（worldgen.json 与数据包共用）

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string_view>

namespace rupina::structures {
namespace {

using Json = nlohmann::json;

bool readText(std::filesystem::path const& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

// —— 只读 JSON 访问（缺失/类型不符一律 false，由调用方决定降级）——
int findInt(Json const& obj, char const* key, int32_t& out) {
    auto const it = obj.find(key);
    if (it == obj.end() || !it->is_number_integer()) return 0;
    out = it->get<int32_t>();
    return 1;
}

int findString(Json const& obj, char const* key, std::string& out) {
    auto const it = obj.find(key);
    if (it == obj.end() || !it->is_string()) return 0;
    out = it->get<std::string>();
    return 1;
}

// placement 的标量参数（A/B 的全部放置语义）。返回 false 只带 why，不改 out 的业务字段。
bool parsePlacement(Json const& placement, VanillaSet& out, std::string& why) {
    (void)findString(placement, "type", out.placementType);
    (void)findInt(placement, "salt", out.salt);
    // frequency：原版默认 1.0（必出）。字段可能在但为 0（极稀有），所以按"有没有键"记 hasFrequency。
    if (auto const it = placement.find("frequency"); it != placement.end() && it->is_number()) {
        out.frequency    = it->get<double>();
        out.hasFrequency = true;
    }
    std::string text;
    if (findString(placement, "spread_type", text))
        out.spreadType = (text == "triangular") ? SpreadType::Triangular : SpreadType::Linear;
    if (findString(placement, "frequency_reduction_method", text)) {
        if (text == "legacy_type_1") out.frequencyReduction = FrequencyReduction::LegacyType1;
        else if (text == "legacy_type_2") out.frequencyReduction = FrequencyReduction::LegacyType2;
        else if (text == "legacy_type_3") out.frequencyReduction = FrequencyReduction::LegacyType3;
    }
    // locate_offset = [x, y, z]（不参与生成，只影响 /locate 落点）
    if (auto const it = placement.find("locate_offset"); it != placement.end() && it->is_array() && it->size() >= 3) {
        if ((*it)[0].is_number_integer()) out.locateOffsetX = (*it)[0].get<int32_t>();
        if ((*it)[2].is_number_integer()) out.locateOffsetZ = (*it)[2].get<int32_t>();
    }
    bool const ring = out.placementType == "minecraft:concentric_rings";
    if (ring) {
        // 要塞的环形网格：没有 spacing/separation，本插件不铺这种网格（见 buildVanillaStructureDefs）。
        // 仍然把它读进来并存库 —— 探针要能如实回答"数据里到底有什么"，而不是"我们跳过了什么"。
        (void)findInt(placement, "count", out.ringCount);
        (void)findInt(placement, "distance", out.ringDistance);
        (void)findInt(placement, "spread", out.ringSpread);
        (void)findString(placement, "preferred_biomes", out.preferredBiomes);
        return true;
    }
    if (!findInt(placement, "spacing", out.spacing)) {
        why = "placement.spacing 缺失或不是整数";
        return false;
    }
    if (!findInt(placement, "separation", out.separation)) {
        why = "placement.separation 缺失或不是整数";
        return false;
    }
    // 原版取值范围是 nextInt(spacing − separation)：等于 0 时 Java 会抛，这里提前拒掉。
    if (out.spacing <= out.separation || out.separation < 0) {
        why = "placement.spacing 必须 > separation ≥ 0（实际 " + std::to_string(out.spacing) + "/" +
              std::to_string(out.separation) + "）";
        return false;
    }
    return true;
}

// 一条 structure_set：placement + 引用表
bool parseSet(Json const& root, std::string const& id, VanillaSet& out, std::string& why) {
    auto const placement = root.find("placement");
    if (placement == root.end() || !placement->is_object()) {
        why = "缺 placement 对象";
        return false;
    }
    if (!parsePlacement(*placement, out, why)) return false;
    auto const items = root.find("structures");
    if (items == root.end() || !items->is_array()) {
        why = "缺 structures 引用数组";
        return false;
    }
    for (auto const& item : *items) {
        auto const ref = item.find("structure");
        if (ref == item.end() || !ref->is_string()) continue;
        int32_t weight = 1;
        (void)findInt(item, "weight", weight);
        out.items.emplace_back(ref->get<std::string>(), weight);
    }
    if (out.items.empty()) {
        why = "structures 引用数组为空";
        return false;
    }
    out.id = id;
    return true;
}

// max_distance_from_center：本版数据是整数；原版也允许 {horizontal, vertical} 对象。
// 3D 语义（D）：水平 ±a、垂直 ±a，以起始片最低 Y 为中心 —— 垂直半宽这里一并读出来。
void parseMaxDistance(Json const& root, VanillaStructure& out) {
    auto const it = root.find("max_distance_from_center");
    if (it == root.end()) return;
    if (it->is_number_integer()) {
        out.maxDistanceFromCenter = it->get<int32_t>();
        return;
    }
    if (!it->is_object()) return;
    int32_t horizontal = out.maxDistanceFromCenter;
    int32_t vertical   = out.maxDistanceFromCenter;
    (void)findInt(*it, "horizontal", horizontal);
    if (findInt(*it, "vertical", vertical)) {
        out.hasVerticalMaxDistance = true;
        out.maxDistanceVertical    = vertical;
    }
    out.maxDistanceFromCenter = horizontal;
}

// 一条 structure：只留本插件消费/记录的字段
bool parseStructure(Json const& root, std::string const& id, VanillaStructure& out) {
    if (!findString(root, "type", out.type)) return false;
    out.id = id;
    (void)findString(root, "start_pool", out.startPool);
    // start_jigsaw_name：起点对齐到"这个 jigsaw 方块"（古城 city_anchor）。原版是 ResourceLocation；
    // 这里原样保留字符串，比较时两侧都去命名空间（见 jigsaw::sameJigsawName）。
    (void)findString(root, "start_jigsaw_name", out.startJigsawName);
    (void)findInt(root, "size", out.size);
    if (auto const hack = root.find("use_expansion_hack"); hack != root.end() && hack->is_boolean())
        out.useExpansionHack = hack->get<bool>();
    parseMaxDistance(root, out);

    if (auto const projection = root.find("project_start_to_heightmap");
        projection != root.end() && projection->is_string())
        (void)parseHeightmapProjection(projection->get<std::string>(), out.projection);

    // terrain_adaptation（原版字段）：五档小写串。认不出就保持 none（不猜），并由调用方记一条日志。
    if (auto const adaptation = root.find("terrain_adaptation");
        adaptation != root.end() && adaptation->is_string()) {
        out.terrainAdaptationText = adaptation->get<std::string>();
        out.hasTerrainAdaptation = parseTerrainAdaptation(out.terrainAdaptationText, out.terrainAdaptation);
    }

    // —— A：biomes 标签引用（"#minecraft:has_structure/xxx"）；也有直接写群系 id 数组的写法 ——
    if (auto const biomes = root.find("biomes"); biomes != root.end() && biomes->is_string())
        out.biomeTag = biomes->get<std::string>();

    // —— C/E：原版其它字段，读了并如实记录 ——
    (void)findString(root, "step", out.step);
    (void)findInt(root, "dimension_padding", out.dimensionPadding);
    (void)findString(root, "liquid_settings", out.liquidSettings);
    (void)findString(root, "mineshaft_type", out.mineshaftType);
    (void)findString(root, "biome_temp", out.biomeTemperature);
    if (auto const so = root.find("spawn_overrides"); so != root.end() && so->is_object())
        out.spawnOverrideCount = int32_t(so->size());
    if (auto const pa = root.find("pool_aliases"); pa != root.end() && pa->is_array())
        out.poolAliasCount = int32_t(pa->size());
    if (auto const height = root.find("height"); height != root.end() && height->is_object()) {
        (void)findInt(*height, "min_inclusive", out.heightMin);
        (void)findInt(*height, "max_inclusive", out.heightMax);
        out.hasHeight = true;
    }

    // start_height：认不出就保持 hasStartHeight=false（落位沿用"地表"），绝不猜一个高度。
    auto const startHeight = root.find("start_height");
    if (startHeight == root.end() || !startHeight->is_object()) return true;
    StartHeightRange range;
    if (readStartHeightProvider(*startHeight, range)) {
        out.startHeight    = range;
        out.hasStartHeight = true;
    }
    return true;
}

// 结构与结构集两段解析（从 loadVanillaWorldgen 抽出，R413 单函数 ≤60 行）。
// 顺序：先结构（结构集要引用它们），再结构集；各自逐条降级，不因为一条坏了就放弃整份数据。
void collectDefs(Json const& root, VanillaWorldgen& out) {
    auto const sets       = root.find("structure_set");
    auto const structures = root.find("structure");
    for (auto const& item : structures->items()) {
        VanillaStructure parsed;
        if (!parseStructure(item.value(), item.key(), parsed)) {
            ++out.issues;
            logInfo("[struct] 原版结构定义跳过 | {} 缺 type（期望字符串），实际 {}", item.key(),
                    item.value().dump().substr(0, 40));
            continue;
        }
        out.structures.push_back(std::move(parsed));
    }
    for (auto const& item : sets->items()) {
        VanillaSet  parsed;
        std::string why;
        if (!parseSet(item.value(), item.key(), parsed, why)) {
            ++out.skippedSets;
            ++out.issues;
            logInfo("[struct] 原版结构集跳过 | {} 原因={}", item.key(), why);
            continue;
        }
        out.sets.push_back(std::move(parsed));
    }
    out.setsSeen = int(sets->size());   // 先记"读到多少个"：放不进网格的也算读到了
}

} // namespace

VanillaWorldgen loadVanillaWorldgen(std::filesystem::path const& path) {
    VanillaWorldgen out;
    if (path.empty()) {
        out.message = "未找到 worldgen.json";
        return out;
    }
    out.source = path.generic_string();
    std::string text;
    if (!readText(path, text)) {
        out.message = out.source + " 读不出来";
        return out;
    }
    Json root;
    try {
        root = Json::parse(text);
    } catch (std::exception const& e) {
        out.message = out.source + " JSON 解析失败：" + e.what();
        return out;
    }
    auto const sets       = root.find("structure_set");
    auto const structures = root.find("structure");
    if (sets == root.end() || !sets->is_object() || structures == root.end() || !structures->is_object()) {
        out.message = out.source + " 缺 structure_set/structure 对象";
        return out;
    }

    // 三段顺序：先结构（set 要引用它们），再结构集，最后统计模板池/处理器（S4/S5 用）
    collectDefs(root, out);
    auto const pools = root.find("template_pool");
    if (pools != root.end() && pools->is_object()) out.templatePools = int(pools->size());
    auto const proc = root.find("processor_list");
    if (proc != root.end() && proc->is_object()) out.processors = int(proc->size());

    out.loaded  = true;
    out.message = "结构集=" + std::to_string(out.sets.size()) + "/" + std::to_string(out.setsSeen) +
                  " 结构=" + std::to_string(out.structures.size()) +
                  " 模板池=" + std::to_string(out.templatePools) + " 处理器=" + std::to_string(out.processors) +
                  " 跳过集=" + std::to_string(out.skippedSets);
    return out;
}

std::string findVanillaWorldgenPath() {
    constexpr char const* kCandidates[] = {"mods/Rupina/packs/structures/worldgen.json",
                                           "packs/structures/worldgen.json"};
    std::error_code ec;
    for (char const* candidate : kCandidates)
        if (std::filesystem::is_regular_file(std::filesystem::path(candidate), ec)) return candidate;
    return {};
}

} // namespace rupina::structures
