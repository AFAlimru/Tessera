// 拼图第一步（S4）：template_pool 解析。只读数据、不装配。
//
// 先后顺序：池决定"下一块能从哪些模板里挑"，连接器决定"往哪接、接哪个名字"。池是纯 JSON
//（现在就能做完并验收）；连接器长在模板的方块实体上，而当前 `.bin` 在转换期就把
// minecraft:jigsaw 过滤掉了（packs/structures/blockmap.json 的 filter）。
#include "structures/StructureJigsaw.h"

#include "structures/Log.h"
#include "structures/NbtScan.h"

#include <nlohmann/json.hpp>

#include <cstring>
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

std::string_view withoutNamespace(std::string_view id) {
    auto const cut = id.find(':');
    return cut == std::string_view::npos ? id : id.substr(cut + 1);
}

PoolElementKind kindOf(std::string_view elementType) {
    std::string_view const name = withoutNamespace(elementType);
    if (name == "single_pool_element") return PoolElementKind::Single;
    if (name == "legacy_single_pool_element") return PoolElementKind::LegacySingle;
    if (name == "list_pool_element") return PoolElementKind::List;
    if (name == "feature_pool_element") return PoolElementKind::Feature;
    if (name == "empty_pool_element") return PoolElementKind::Empty;
    return PoolElementKind::Unknown;
}

// 单条元素：element 对象里的 element_type / location / projection / processors
PoolElement parseElement(Json const& element) {
    PoolElement out;
    auto const  type = element.find("element_type");
    if (type != element.end() && type->is_string()) out.kind = kindOf(type->get<std::string>());
    auto const location = element.find("location");
    if (location != element.end() && location->is_string()) out.location = location->get<std::string>();
    auto const projection = element.find("projection");
    if (projection != element.end() && projection->is_string()) out.projection = projection->get<std::string>();
    if (projection == element.end() && element.contains("projection")) out.projection = "?";
    auto const processors = element.find("processors");
    // "minecraft:empty" 是"没有处理器"的显式写法；单个字符串与数组两种形态都见过
    if (processors != element.end()) {
        if (processors->is_string()) {
            std::string const name = processors->get<std::string>();
            if (withoutNamespace(name) != "empty") out.processors = 1;
        } else if (processors->is_array()) {
            out.processors = int(processors->size());
        }
    }
    return out;
}

bool parsePool(Json const& root, std::string const& id, VanillaPool& out, std::string& why) {
    auto const elements = root.find("elements");
    if (elements == root.end() || !elements->is_array()) {
        why = "缺 elements 数组";
        return false;
    }
    out.id = id;
    auto const fallback = root.find("fallback");
    if (fallback != root.end() && fallback->is_string()) out.fallback = fallback->get<std::string>();
    for (auto const& item : *elements) {
        int weight = 1;
        auto const weightIt = item.find("weight");
        if (weightIt != item.end() && weightIt->is_number_integer()) weight = weightIt->get<int>();
        auto const element = item.find("element");
        if (element == item.end() || !element->is_object()) {
            ++out.unsupported;
            continue;
        }
        PoolElement parsed = parseElement(*element);
        parsed.weight      = weight;
        switch (parsed.kind) {
            case PoolElementKind::Single:
            case PoolElementKind::LegacySingle:
            case PoolElementKind::List: ++out.templates; break;
            default: ++out.unsupported; break;
        }
        out.elements.push_back(std::move(parsed));
    }
    return true;
}

} // namespace

char const* poolElementKindName(PoolElementKind kind) {
    switch (kind) {
        case PoolElementKind::Single: return "single";
        case PoolElementKind::LegacySingle: return "legacy_single";
        case PoolElementKind::List: return "list";
        case PoolElementKind::Feature: return "feature";
        case PoolElementKind::Empty: return "empty";
        case PoolElementKind::Unknown: return "unknown";
    }
    return "unknown";
}

JigsawWorldgen loadJigsawPools(std::filesystem::path const& path) {
    JigsawWorldgen out;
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
    auto const pools = root.find("template_pool");
    if (pools == root.end() || !pools->is_object()) {
        out.message = out.source + " 缺 template_pool 对象";
        return out;
    }
    out.poolsSeen = int(pools->size());
    for (auto const& item : pools->items()) {
        VanillaPool parsed;
        std::string why;
        if (!parsePool(item.value(), item.key(), parsed, why)) {
            ++out.issues;
            logInfo("[struct] 模板池跳过 | {} 原因={}", item.key(), why);
            continue;
        }
        ++out.poolsLoaded;
        out.elements += int(parsed.elements.size());
        for (PoolElement const& element : parsed.elements) ++out.byKind[int(element.kind)];
        out.pools.push_back(std::move(parsed));
    }
    out.loaded  = true;
    out.message = "池=" + std::to_string(out.poolsLoaded) + "/" + std::to_string(out.poolsSeen) +
                  " 元素=" + std::to_string(out.elements) + " 可摆模板元素=" +
                  std::to_string(out.byKind[int(PoolElementKind::Single)] +
                                 out.byKind[int(PoolElementKind::LegacySingle)] +
                                 out.byKind[int(PoolElementKind::List)]) +
                   " feature=" + std::to_string(out.byKind[int(PoolElementKind::Feature)]) +
                   " empty=" + std::to_string(out.byKind[int(PoolElementKind::Empty)]) + " 跳过池=" +
                   std::to_string(out.issues);
    return out;
}

namespace {

// 定长拷贝（不用 printf 族：R410 要求日志/输出走 Diag，这里只是搬数据）
void copyText(char* dst, size_t cap, std::string const& text) {
    size_t const n = text.size() < cap - 1 ? text.size() : cap - 1;
    std::memcpy(dst, text.data(), n);
    dst[n] = '\0';
}

} // namespace

int collectConnectors(NbtTemplate const& tpl, TemplateConnector* out, int cap) {
    if (!out || cap <= 0) return 0;
    int n = 0;
    for (NbtConnector const& source : tpl.connectors) {
        if (n >= cap) break;
        std::string name;
        std::string target;
        std::string pool;
        std::string joint;
        std::string finalState;
        // 五个字段各自独立读：缺一个也保留这一条（装配器按"没有 target = 死端"处理）
        (void)detail::readRootString(source.nbt, "name", name);
        (void)detail::readRootString(source.nbt, "target", target);
        (void)detail::readRootString(source.nbt, "pool", pool);
        (void)detail::readRootString(source.nbt, "joint", joint);
        (void)detail::readRootString(source.nbt, "final_state", finalState);
        TemplateConnector& connector = out[n++];
        connector.x                  = source.x;
        connector.y                  = source.y;
        connector.z                  = source.z;
        connector.facing             = source.facing;
        copyText(connector.name, sizeof(connector.name), name);
        copyText(connector.target, sizeof(connector.target), target);
        copyText(connector.pool, sizeof(connector.pool), pool);
        copyText(connector.joint, sizeof(connector.joint), joint);
        copyText(connector.finalState, sizeof(connector.finalState), finalState);
    }
    return n;
}

JigsawWorldgen const& cachedJigsawPools() {
    static thread_local JigsawWorldgen const cached = loadJigsawPools(jigsawWorldgenPath());
    return cached;
}

std::filesystem::path jigsawWorldgenPath() {
    constexpr char const* kCandidates[] = {"mods/Rupina/packs/structures/worldgen.json",
                                           "packs/structures/worldgen.json"};
    std::error_code ec;
    for (char const* candidate : kCandidates)
        if (std::filesystem::is_regular_file(std::filesystem::path(candidate), ec)) return candidate;
    return {};
}

} // namespace rupina::structures
