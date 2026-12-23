#include "core/versions/Profiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <exception>
#include <fstream>
#include <map>
#include <mutex>
#include <vector>

namespace tessera::versions {
namespace {

using json = nlohmann::json;

struct State {
    std::mutex                                        mutex;
    std::vector<std::shared_ptr<JavaProfile>>         java;
    std::vector<std::shared_ptr<BedrockProfile>>      bedrock;
    std::shared_ptr<JavaProfile const>                activeJava;
    std::shared_ptr<BedrockProfile const>             activeBedrock;
    bool                                              loaded{false};
};

State& state() {
    static State instance;
    return instance;
}

int majorOf(json const& value, int fallback = 0) {
    if (value.is_number_integer()) return value.get<int>();
    if (value.is_number_unsigned()) return int(value.get<unsigned>());
    if (value.is_array() && !value.empty()) return majorOf(value.front(), fallback);
    if (value.is_object()) {
        if (value.contains("min_inclusive")) return majorOf(value["min_inclusive"], fallback);
        if (value.contains("min_format")) return majorOf(value["min_format"], fallback);
    }
    return fallback;
}

int packFormatOf(std::optional<std::string> const& text) {
    if (!text || text->empty()) return 0;
    json doc = json::parse(*text, nullptr, false, true);
    if (doc.is_discarded() || !doc.is_object()) return 0;
    auto const& pack = doc.contains("pack") && doc["pack"].is_object() ? doc["pack"] : doc;
    if (pack.contains("pack_format")) return majorOf(pack["pack_format"]);
    if (pack.contains("max_format")) return majorOf(pack["max_format"]);
    if (pack.contains("min_format")) return majorOf(pack["min_format"]);
    if (pack.contains("supported_formats")) return majorOf(pack["supported_formats"]);
    return 0;
}

void addDefaults(State& s) {
    auto java = [](char const* name, int dataVersion, int minFormat, int maxFormat) {
        auto p       = std::make_shared<JavaProfile>();
        p->name      = name;
        p->dataVersion = dataVersion;
        p->minPackFormat = minFormat;
        p->maxPackFormat = maxFormat;
        return p;
    };
    s.java = {
        java("1.21.4", 4189, 46, 46),
        java("26.1.2", 4790, 84, 84),
        java("26.3", 5023, 97, 97),
    };
    auto bedrock = std::make_shared<BedrockProfile>();
    bedrock->name = "1.26.60";
    s.bedrock = {bedrock};
    s.activeJava = s.java.back();
    s.activeBedrock = s.bedrock.back();
}

std::filesystem::path versionsDir(std::filesystem::path const& dataDir) {
    std::filesystem::path const sibling = dataDir.parent_path() / "versions";
    if (std::filesystem::is_directory(sibling)) return sibling;
    if (std::filesystem::is_directory(dataDir / "versions")) return dataDir / "versions";
    if (std::filesystem::is_directory(dataDir / "java") || std::filesystem::is_directory(dataDir / "bedrock"))
        return dataDir;
    return {};
}

std::shared_ptr<JavaProfile> readJava(std::filesystem::path const& path) {
    std::ifstream stream(path);
    if (!stream) return nullptr;
    json doc = json::parse(stream, nullptr, false, true);
    if (doc.is_discarded() || !doc.is_object()) return nullptr;
    auto profile          = std::make_shared<JavaProfile>();
    profile->name         = doc.value("version", path.parent_path().filename().string());
    profile->dataVersion  = doc.value("dataVersion", 0);
    profile->minPackFormat = doc.value("minPackFormat", doc.value("packFormat", 0));
    profile->maxPackFormat = doc.value("maxPackFormat", profile->minPackFormat);
    profile->note         = doc.value("note", std::string{});
    return profile->dataVersion > 0 ? profile : nullptr;
}

std::shared_ptr<BedrockProfile> readBedrock(std::filesystem::path const& path) {
    std::ifstream stream(path);
    if (!stream) return nullptr;
    json doc = json::parse(stream, nullptr, false, true);
    if (doc.is_discarded() || !doc.is_object()) return nullptr;
    auto profile            = std::make_shared<BedrockProfile>();
    profile->name           = doc.value("target", path.parent_path().filename().string());
    profile->mappingTarget  = doc.value("mappingTarget", profile->name);
    profile->note           = doc.value("note", std::string{});
    std::string const mapping = doc.value("mapping", std::string{});
    if (!mapping.empty()) profile->mappingPath = path.parent_path() / mapping;
    return profile;
}

} // namespace

void load(std::filesystem::path const& dataDir) {
    std::lock_guard lock(state().mutex);
    auto& s = state();
    addDefaults(s);
    s.loaded = true;
    std::filesystem::path const dir = versionsDir(dataDir);
    if (dir.empty()) return;
    std::error_code ec;
    try {
        for (auto const& entry : std::filesystem::directory_iterator(dir / "java", ec)) {
            if (!entry.is_directory(ec)) continue;
            if (auto profile = readJava(entry.path() / "profile.json")) s.java.push_back(std::move(profile));
        }
    } catch (std::exception const&) {}
    try {
        for (auto const& entry : std::filesystem::directory_iterator(dir / "bedrock", ec)) {
            if (!entry.is_directory(ec)) continue;
            if (auto profile = readBedrock(entry.path() / "profile.json")) s.bedrock.push_back(std::move(profile));
        }
    } catch (std::exception const&) {
    }
    {
        std::map<std::string, std::shared_ptr<JavaProfile>> unique;
        for (auto const& profile : s.java) unique[profile->name] = profile;
        s.java.clear();
        for (auto const& [_, profile] : unique) s.java.push_back(profile);
        std::sort(s.java.begin(), s.java.end(),
                  [](auto const& a, auto const& b) { return a->dataVersion < b->dataVersion; });
    }
    {
        std::map<std::string, std::shared_ptr<BedrockProfile>> unique;
        for (auto const& profile : s.bedrock) unique[profile->name] = profile;
        s.bedrock.clear();
        for (auto const& [_, profile] : unique) s.bedrock.push_back(profile);
        std::sort(s.bedrock.begin(), s.bedrock.end(),
                  [](auto const& a, auto const& b) { return a->name < b->name; });
    }
    if (!s.java.empty()) s.activeJava = s.java.back();
    if (!s.bedrock.empty()) s.activeBedrock = s.bedrock.back();
}

std::shared_ptr<JavaProfile const> selectJava(std::optional<std::string> const& packMcmeta) {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (s.java.empty()) return s.activeJava;
    int const format = packFormatOf(packMcmeta);
    if (format <= 0) return s.activeJava;
    std::shared_ptr<JavaProfile> best;
    for (auto const& profile : s.java) {
        if (profile->minPackFormat <= format && format <= profile->maxPackFormat) {
            if (!best || profile->dataVersion > best->dataVersion) best = profile;
        }
    }
    if (!best) {
        for (auto const& profile : s.java)
            if (profile->minPackFormat <= format && (!best || profile->dataVersion > best->dataVersion))
                best = profile;
    }
    if (!best) best = *std::min_element(s.java.begin(), s.java.end(),
                                        [](auto const& a, auto const& b) { return a->dataVersion < b->dataVersion; });
    return best;
}

void setActiveJava(std::shared_ptr<JavaProfile const> profile) {
    if (!profile) return;
    std::lock_guard lock(state().mutex);
    state().activeJava = std::move(profile);
}

std::shared_ptr<JavaProfile const> activeJava() {
    std::lock_guard lock(state().mutex);
    return state().activeJava;
}

std::shared_ptr<BedrockProfile const> activeBedrock() {
    std::lock_guard lock(state().mutex);
    return state().activeBedrock;
}

std::filesystem::path mappingPath() {
    std::lock_guard lock(state().mutex);
    return state().activeBedrock ? state().activeBedrock->mappingPath : std::filesystem::path{};
}

int activeJavaDataVersion() {
    std::lock_guard lock(state().mutex);
    return state().activeJava ? state().activeJava->dataVersion : 0;
}

std::string report() {
    auto& s = state();
    std::lock_guard lock(s.mutex);
    std::string out = "java profiles:";
    for (auto const& profile : s.java) out += " " + profile->name + "(" + std::to_string(profile->dataVersion) + ")";
    out += "; bedrock profiles:";
    for (auto const& profile : s.bedrock) out += " " + profile->name;
    return out;
}

} // namespace tessera::versions
