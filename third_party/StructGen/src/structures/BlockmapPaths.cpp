// 映射表数据根路径解析的实现。候选顺序见头文件；判据是「目录里有 blockmap.json」。
#include "structures/BlockmapPaths.h"

#include "structures/Log.h"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <fstream>
#include <mutex>
#include <system_error>
#include <utility>

namespace rupina::structures {
namespace {

constexpr char const* kTableFile = "blockmap.json";
constexpr char const* kDirEnv = "STRUCTGEN_BLOCKMAP_DIR";
constexpr char const* kProfileEnv = "STRUCTGEN_PROFILE";
constexpr char const* kProfilesFile = "profiles.json";
// 与 docs/MAPPING.md §2 的候选同序；改这里必须同改 tools/blockmap/paths.py，
// 否则会出现「Python 读新表、运行期读旧表」的静默漂移。
// 相对路径同时给「工作区根」与「mods/Rupina」「mods/StructGen」三种 cwd 形态：
// 探针/服务器多数从工作区根跑，但 Rupina 的离线探针习惯在 mods/Rupina 下跑。
constexpr char const* kCandidates[] = {
    "mods/StructGen/data/blockmap",
    "../StructGen/data/blockmap",
    "../../mods/StructGen/data/blockmap",
    "mods/Rupina/packs/structures",
    "packs/structures",
};

std::mutex            gDirMutex;
std::filesystem::path gDirOverride;
std::mutex            gProfileMutex;
std::string           gProfileOverride;

bool hasTable(std::filesystem::path const& dir) {
    if (dir.empty()) return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / kTableFile, ec);
}

std::filesystem::path fromEnv() {
    char const* raw = std::getenv(kDirEnv);
    if (raw == nullptr || raw[0] == '\0') return {};
    std::filesystem::path const dir = raw;
    if (hasTable(dir)) return dir;
    // 环境变量显式给了却不可用：大声说明，但不静默当成"没设置"——那会让测试以为命中了新表。
    logInfo("[struct] {} 指向的目录缺 {} → 忽略，按默认候选继续 | dir={}", kDirEnv, kTableFile,
            dir.generic_string());
    return {};
}

std::filesystem::path overrideDir() {
    std::lock_guard<std::mutex> lock(gDirMutex);
    return gDirOverride;
}

std::string profileOverride() {
    std::lock_guard<std::mutex> lock(gProfileMutex);
    if (!gProfileOverride.empty()) return gProfileOverride;
    char const* raw = std::getenv(kProfileEnv);
    return raw ? std::string(raw) : std::string{};
}

std::filesystem::path profileDir(std::filesystem::path const& base, std::string const& profile) {
    if (profile.empty() || base.empty()) return base;
    std::ifstream stream(base / kProfilesFile, std::ios::binary);
    if (!stream) {
        logInfo("[struct] 找不到版本档清单 {}，按默认目录继续 | profile={}", (base / kProfilesFile).generic_string(),
                profile);
        return base;
    }
    try {
        nlohmann::json const doc = nlohmann::json::parse(stream);
        auto const& profiles = doc.at("profiles");
        auto const found = profiles.find(profile);
        if (found == profiles.end()) {
            logInfo("[struct] 版本档 {} 不在 {}，按默认目录继续", profile, (base / kProfilesFile).generic_string());
            return base;
        }
        std::filesystem::path root = base / kProfilesFile;
        if (found->is_object()) {
            if (auto const it = found->find("root"); it != found->end() && it->is_string()) {
                root = base / it->get<std::string>();
            } else {
                root = base / "profiles" / profile;
            }
        } else {
            root = base / "profiles" / profile;
        }
        if (hasTable(root)) return root;
        logInfo("[struct] 版本档 {} 指向的目录缺 {} → 按默认目录继续 | dir={}", profile, kTableFile,
                root.generic_string());
    } catch (std::exception const& error) {
        logInfo("[struct] 版本档清单解析失败 {}: {} → 按默认目录继续", (base / kProfilesFile).generic_string(),
                error.what());
    }
    return base;
}

std::filesystem::path baseDir() {
    if (std::filesystem::path const override = overrideDir(); !override.empty()) return override;
    if (std::filesystem::path const env = fromEnv(); !env.empty()) return env;
    for (char const* candidate : kCandidates) {
        std::filesystem::path const dir = candidate;
        if (hasTable(dir)) return dir;
    }
    return {};
}

} // namespace

void setBlockmapDir(std::filesystem::path dir) {
    std::lock_guard<std::mutex> lock(gDirMutex);
    gDirOverride = std::move(dir);
}

void setBlockmapProfile(std::string name) {
    std::lock_guard<std::mutex> lock(gProfileMutex);
    gProfileOverride = std::move(name);
}

std::string blockmapProfile() { return profileOverride(); }

std::filesystem::path blockmapDir() {
    std::filesystem::path const base = baseDir();
    return profileDir(base, profileOverride());
}

std::filesystem::path blockmapDirLogged(char const* tag) {
    std::filesystem::path const dir = blockmapDir();
    if (dir.empty()) {
        logInfo("[{}] 映射表目录不可用（四个候选都没有 {}）→ 只写方块名，不写状态", tag, kTableFile);
    } else {
        logInfo("[{}] 映射表目录 = {}", tag, dir.generic_string());
    }
    return dir;
}

} // namespace rupina::structures
