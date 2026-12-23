// Java state catalogue + Bedrock target mapping.
// The 1.26.60 profile calls the statically linked StructGen BlockMap for target
// name/states; the 1.26.20 profile uses the Chunker TSV exported by StructGen.
// The compiled Chunker table below is the state catalogue and development fallback.
// min_data_version \t java_name \t java_properties \t bedrock_name \t bedrock_states
#include "core/java/JavaPack.h"
#include "core/versions/Profiles.h"
#include "structures/BlockMap.h"

#include <zlib.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
#include "../../../third_party/chunker/GeneratedChunkerMappings.inc"
} // namespace

namespace tessera::java {

namespace {

std::string_view stripNamespace(std::string_view name) {
    auto const colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

struct RawRow {
    int         version;
    std::string bedrock;
    std::string states;
};
using RawTable = std::map<std::string, std::map<std::string, std::vector<RawRow>>>;

void parse(std::string_view table, RawTable& out) {
    std::string_view rest{table};
    while (!rest.empty()) {
        auto const       end  = rest.find('\n');
        std::string_view line = rest.substr(0, end);
        rest                  = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line.front() == '#') continue;
        std::string_view cols[5];
        int              n = 0;
        for (; n < 5; ++n) {
            auto const tab = line.find('\t');
            cols[n]        = line.substr(0, tab);
            if (tab == std::string_view::npos) {
                ++n;
                break;
            }
            line = line.substr(tab + 1);
        }
        if (n < 5) continue;
        int version = 0;
        for (char c : cols[0])
            if (c >= '0' && c <= '9') version = version * 10 + (c - '0');
        std::string_view bedrock = cols[3];
        if (bedrock.starts_with("minecraft:")) bedrock = bedrock.substr(10);
        out[std::string(stripNamespace(cols[1]))][std::string(cols[2])].push_back(
            RawRow{version, std::string(bedrock), std::string(cols[4])});
    }
}

std::string decompressZlib(std::string const& packed) {
    uLongf size = static_cast<uLongf>(packed.size()) * 4 + 4096;
    for (;;) {
        std::string out(size, '\0');
        uLongf      actual = size;
        int const   result = uncompress(reinterpret_cast<Bytef*>(out.data()), &actual,
                                        reinterpret_cast<Bytef const*>(packed.data()), static_cast<uLong>(packed.size()));
        if (result == Z_OK) {
            out.resize(actual);
            return out;
        }
        if (result != Z_BUF_ERROR || size > (1u << 30)) throw std::runtime_error("cannot decompress the block table");
        size *= 2;
    }
}

std::string loadText() {
    std::filesystem::path const path = versions::mappingPath();
    if (!path.empty()) {
        std::ifstream stream(path, std::ios::binary);
        if (stream) {
            std::string packed((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
            try {
                if (path.extension() == ".z") return decompressZlib(packed);
                return packed;
            } catch (std::exception const&) {
                // broken profile table falls back to the compiled table
            }
        }
    }
    std::string table(kChunkerMappingRawSize, '\0');
    uLongf      size   = static_cast<uLongf>(table.size());
    auto const  result = uncompress(
        reinterpret_cast<Bytef*>(table.data()), &size, kChunkerMappingCompressed,
        static_cast<uLong>(sizeof(kChunkerMappingCompressed))
    );
    if (result != Z_OK) throw std::runtime_error("cannot decompress the Chunker block table");
    table.resize(size);
    return table;
}

std::mutex                                       gSgMutex;
std::filesystem::path                            gSgPath;
std::shared_ptr<rupina::structures::BlockMap>    gSgMap;
bool                                             gSgTried = false;

std::shared_ptr<rupina::structures::BlockMap const> structGenMap() {
    std::lock_guard lock(gSgMutex);
    if (gSgTried) return gSgMap;
    gSgTried = true;
    if (gSgPath.empty()) return {};
    auto map = std::make_shared<rupina::structures::BlockMap>();
    std::string message;
    if (map->load(gSgPath, message)) gSgMap = std::move(map);
    return gSgMap;
}

std::optional<RawRow> mapWithStructGen(std::string_view name, std::string_view props, RawRow const& fallback) {
    auto const map = structGenMap();
    if (!map) return std::nullopt;
    std::vector<rupina::structures::BlockState> states;
    std::string_view rest{props};
    while (!rest.empty()) {
        auto const        comma = rest.find(',');
        std::string_view pair  = rest.substr(0, comma);
        rest                   = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
        auto const equal       = pair.find('=');
        if (equal == std::string_view::npos) continue;
        states.push_back({std::string(pair.substr(0, equal)), std::string(pair.substr(equal + 1))});
    }
    auto const result = map->map("minecraft:" + std::string(name), states);
    if (result.kind != rupina::structures::BlockKind::Mapped || result.name.empty()) return std::nullopt;
    std::string bedrock = result.name;
    if (bedrock.starts_with("minecraft:")) bedrock.erase(0, 10);
    std::string out;
    for (auto const& state : result.states) {
        if (!out.empty()) out += ',';
        out += state.key + '=' + state.value;
    }
    return RawRow{fallback.version, std::move(bedrock), std::move(out)};
}

MappingTable build(RawTable const& raw, int dataVersion) {
    MappingTable out;
    bool const useStructGen = [] {
        auto const profile = versions::activeBedrock();
        return profile && profile->name == "1.26.60";
    }();
    for (auto const& [name, slot] : raw) {
        for (auto const& [props, rows] : slot) {
            RawRow const* best = nullptr;
            for (auto const& row : rows) {
                if (dataVersion > 0 && row.version > dataVersion) continue;
                if (!best || row.version >= best->version) best = &row;
            }
            if (best) {
                RawRow mapped = *best;
                if (useStructGen)
                    if (auto sg = mapWithStructGen(name, props, *best)) mapped = std::move(*sg);
                out[name][props] = BedrockState{mapped.version, std::move(mapped.bedrock), std::move(mapped.states)};
            }
        }
    }
    return out;
}

std::mutex gMutex;
RawTable   gRaw;
bool       gRawLoaded = false;
std::map<int, std::unique_ptr<MappingTable>> gSelected;

RawTable const& rawTable() {
    if (!gRawLoaded) {
        parse(loadText(), gRaw);
        gRawLoaded = true;
    }
    return gRaw;
}

} // namespace

MappingTable const& mappingsFor(int javaDataVersion) {
    std::lock_guard lock(gMutex);
    auto const& [it, inserted] = gSelected.try_emplace(javaDataVersion);
    if (inserted) it->second = std::make_unique<MappingTable>(build(rawTable(), javaDataVersion));
    return *it->second;
}

MappingTable const& mappings() { return mappingsFor(versions::activeJavaDataVersion()); }

void setStructGenBlockmap(std::filesystem::path const& blockmapJson) {
    std::lock_guard tableLock(gMutex);
    {
        std::lock_guard lock(gSgMutex);
        gSgPath  = blockmapJson;
        gSgMap.reset();
        gSgTried = false;
    }
    gSelected.clear();
}

} // namespace tessera::java
