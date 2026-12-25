// Java 源态枚举与目标转换分开。Bedrock 方块名、属性和值只来自外部 StructGen.lib。
#include "core/java/Profiles.h"
#include "structures/BlockMap.h"

#include <nlohmann/json.hpp>
#include <zlib.h>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace tessera::java::profiles {
namespace {
namespace sg = rupina::structures;
using Source = std::map<std::string, std::map<std::string, int>>;
constexpr std::string_view kVanilla = "minecraft:";
constexpr std::size_t kMaxCatalogueBytes = 32u << 20; // Java 三列 TSV 的解压预算
constexpr std::size_t kMaxCombinations = 65536;       // 单方块状态枚举上限

std::string catalogue(std::filesystem::path const& file) {
    std::ifstream stream(file, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(stream), {}};
    if (bytes.empty()) throw std::runtime_error("缺少 Java 源态目录");
    std::string raw;
    for (std::size_t size = 1u << 20; size <= kMaxCatalogueBytes; size *= 2) {
        raw.resize(size);
        uLongf length = static_cast<uLongf>(size);
        auto const rc = uncompress(reinterpret_cast<Bytef*>(raw.data()), &length,
                                   reinterpret_cast<Bytef const*>(bytes.data()), static_cast<uLong>(bytes.size()));
        if (rc == Z_OK) { raw.resize(length); return raw; }
        if (rc != Z_BUF_ERROR) break;
    }
    throw std::runtime_error("Java 源态目录解压失败");
}

std::string_view take(std::string_view& rest, char sep) {
    auto const n = rest.find(sep);
    auto const value = rest.substr(0, n);
    rest = n == rest.npos ? std::string_view{} : rest.substr(n + 1);
    return value;
}

Source sources(Input const& input) {
    auto const raw = catalogue(input.catalogue);
    Source result;
    std::string_view text{raw};
    while (!text.empty()) {
        auto line = take(text, '\n');
        if (line.empty()) continue;
        auto const first = take(line, '\t');
        int version{};
        auto const [end, ec] = std::from_chars(first.data(), first.data() + first.size(), version);
        auto const name = take(line, '\t');
        if (ec != std::errc{} || end != first.data() + first.size() || !name.starts_with(kVanilla) || line.find('\t') != line.npos)
            throw std::runtime_error("Java 源态必须仅含版本、名称和 Java 属性");
        auto& states = result[std::string(name)]; // 保留空槽，以免被后续档位补回更新的方块
        if (input.dataVersion && version > input.dataVersion) continue;
        int& selected = states[std::string(line)];
        selected = std::max(selected, version);
    }
    return result;
}

// SG 新增而 Java 枚举表尚未收录的方块，从该档位的 Java 属性域展开。
void extend(Source& source, Input const& input) {
    std::ifstream stream(input.directory / "java_space.json");
    auto const doc = nlohmann::json::parse(stream);
    for (auto const& [name, def] : doc.at("blocks").items()) {
        if (source.contains(name) || !name.starts_with(kVanilla)) continue;
        std::vector<std::string> rows{std::string{}};
        for (auto const& [key, values] : def.at("keys").items()) {
            if (!values.is_array() || values.empty() || rows.size() > kMaxCombinations / values.size())
                throw std::runtime_error("SG 状态域无效：" + name);
            std::vector<std::string> expanded;
            expanded.reserve(rows.size() * values.size());
            for (auto const& prefix : rows)
                for (auto const& value : values)
                    expanded.push_back(prefix + (prefix.empty() ? "" : ",") + key + "=" + value.get<std::string>());
            rows.swap(expanded);
        }
        auto& states = source[name];
        for (auto& row : rows) states.emplace(std::move(row), input.dataVersion);
    }
}

bool translate(sg::BlockMap const& map, std::string const& name, std::string_view props, BedrockState& out) {
    std::vector<sg::BlockState> states;
    while (!props.empty()) {
        auto pair = take(props, ',');
        auto const key = take(pair, '=');
        if (key.empty() || pair.empty()) throw std::runtime_error("Java 属性无效：" + name);
        states.push_back({std::string(key), std::string(pair)});
    }
    auto const target = map.map(name, states);
    if (target.kind != sg::BlockKind::Mapped || target.name.empty()) return false;
    out.name = target.name.starts_with(kVanilla) ? target.name.substr(kVanilla.size()) : target.name;
    for (auto const& state : target.states) {
        if (!out.states.empty()) out.states += ',';
        out.states += state.key + '=' + state.value;
    }
    return true;
}
} // namespace

std::shared_ptr<MappingTable const> build(Input const& input) {
    sg::BlockMap map;
    std::string error;
    if (!map.load(input.directory / "blockmap.json", error)) throw std::runtime_error(error);
    if (!map.familyCount()) throw std::runtime_error("SG 状态族未加载");
    auto source = sources(input);
    extend(source, input);
    auto table = std::make_shared<MappingTable>();
    for (auto const& [name, rows] : source) {
        std::map<std::string, BedrockState> mapped;
        for (auto const& [props, version] : rows) {
            BedrockState out{version, {}, {}};
            if (translate(map, name, props, out)) mapped.emplace(props, std::move(out));
        }
        if (!mapped.empty()) table->emplace(name.substr(kVanilla.size()), std::move(mapped));
    }
    if (table->empty()) throw std::runtime_error("SG 未生成任何有效方块映射");
    return table;
}
} // namespace tessera::java::profiles
