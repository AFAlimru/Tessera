#include "core/entity/VanillaFiles.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

namespace tessera::entity {
namespace {

namespace fs = std::filesystem;

// vanilla -> {}, vanilla_1.21.50 -> {1, 21, 50}; nothing for other folders (vanilla_music...).
std::optional<std::vector<int>> versionOf(std::string const& name) {
    if (name == "vanilla") return std::vector<int>{};
    if (!name.starts_with("vanilla_")) return std::nullopt;
    std::vector<int>  out;
    std::stringstream in(name.substr(8));
    for (std::string part; std::getline(in, part, '.');) {
        if (part.empty() || part.size() > 6 || !std::all_of(part.begin(), part.end(), [](unsigned char c) { return std::isdigit(c); })) return std::nullopt;
        out.push_back(std::stoi(part));
    }
    if (out.empty()) return std::nullopt;
    return out;
}

} // namespace

VanillaFiles::VanillaFiles(fs::path const& packs) {
    std::vector<std::pair<std::vector<int>, fs::path>> found;
    std::error_code                                    ec;
    for (auto const& e : fs::directory_iterator(packs, ec)) {
        std::error_code e2;
        if (!e.is_directory(e2)) continue;
        auto const u = e.path().filename().u8string();
        if (auto v = versionOf(std::string(u.begin(), u.end()))) found.emplace_back(std::move(*v), e.path());
    }
    std::sort(found.begin(), found.end(), [](auto const& a, auto const& b) { return a.first > b.first; });
    for (auto& f : found) mLayers.push_back(std::move(f.second));
}

// A bundle: 16 bytes (the number of files at 8), then 256 bytes a file (name length, name, and
// at 248 where the file starts after the list and its size), then the files.
VanillaFiles::Archive const& VanillaFiles::archive(size_t layer, std::string const& dir) {
    auto const [it, added] = mArchives.try_emplace({layer, dir});
    if (!added) return it->second;
    Archive& a = it->second;
    a.file     = mLayers[layer] / "__brarchive" / (dir + ".brarchive");
    std::ifstream in(a.file, std::ios::binary);
    char          head[16];
    if (!in || !in.read(head, 16)) return a;
    uint32_t count = 0;
    std::memcpy(&count, head + 8, 4);
    if (count > 100000) return a;
    std::string list(size_t(count) * 256, '\0');
    if (!in.read(list.data(), std::streamsize(list.size()))) return a;
    for (uint32_t i = 0; i < count; ++i) {
        char const* e = list.data() + size_t(i) * 256;
        Entry       x;
        std::memcpy(&x.offset, e + 248, 4);
        std::memcpy(&x.size, e + 252, 4);
        x.offset += 16 + count * 256;
        a.entries.emplace(std::string(e + 1, std::min<size_t>(uint8_t(e[0]), 247)), x);
    }
    return a;
}

std::optional<std::string> VanillaFiles::read(std::string const& path) {
    auto const slash = path.rfind('/');
    if (slash == std::string::npos) return std::nullopt;
    std::string const dir = path.substr(0, slash), name = path.substr(slash + 1);
    for (size_t i = 0; i < mLayers.size(); ++i) {
        if (std::ifstream in(mLayers[i] / path, std::ios::binary); in) {
            std::stringstream s;
            s << in.rdbuf();
            return s.str();
        }
        Archive const& a  = archive(i, dir);
        auto const     it = a.entries.find(name);
        if (it == a.entries.end() || it->second.size > (64u << 20)) continue;
        std::ifstream in(a.file, std::ios::binary);
        std::string   out(it->second.size, '\0');
        if (in.seekg(it->second.offset) && in.read(out.data(), std::streamsize(out.size()))) return out;
    }
    return std::nullopt;
}

} // namespace tessera::entity
