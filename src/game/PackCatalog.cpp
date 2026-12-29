#include "game/PackCatalog.h"
#include "core/java/PackVersion.h"
#include "game/PackSource.h"
#include <nlohmann/json.hpp>

#include <mutex>
#include <utility>

namespace tessera::game::catalog {
namespace ps = packsource;
namespace {
using Json = nlohmann::json;
constexpr unsigned kMaxTextDepth = 24;
std::mutex gCheckerMutex;
Checker    gChecker;
void appendText(Json const& value, std::string& text, unsigned depth) {
    if (depth > kMaxTextDepth) return;
    if (value.is_string()) text += value.get_ref<std::string const&>();
    else if (value.is_array()) {
        for (auto const& entry : value) appendText(entry, text, depth + 1);
    } else if (value.is_object()) {
        auto const key = value.contains("text") && value["text"].is_string() && !value["text"].get_ref<std::string const&>().empty()
            ? "text" : "translate";
        if (value.contains(key) && value[key].is_string()) text += value[key].get_ref<std::string const&>();
        if (value.contains("extra")) appendText(value["extra"], text, depth + 1);
    }
}

std::uint64_t sourceStamp(ps::Source const& src, ps::fs::path const& path) {
    if (src.revision) return src.revision;
    if (!src.javaEdition && src.manifestStamp) return src.manifestStamp;
    return ps::fileStamp(path / (src.javaEdition ? "pack.mcmeta" : "manifest.json"));
}

std::uint64_t stamp(ps::Source const& src, ps::fs::path const& path, std::uint64_t meta) {
    // ZIP 的版本覆盖整个包（包括各层图标）；命中时不需要重新解析覆盖目录。
    if (src.revision) return meta;
    auto const icon = src.javaEdition ? src.assets->stamp("pack.png").value_or(0) : ps::fileStamp(path / "pack_icon.png");
    return java::stampMix(meta, &icon, sizeof(icon));
}

void describe(ps::Source const& src, Row& row, std::string& uuid) {
    row.javaEdition = src.javaEdition;
    row.title = flatten(row.name);
    if (src.javaEdition) {
        auto const& meta = src.javaMetadata;
        if (meta && meta->contains("pack") && (*meta)["pack"].contains("description"))
            row.description = flatten((*meta)["pack"]["description"]);
        if (meta) row.oldVersion = java::olderVersion(*meta);
        return;
    }
    auto const text = src.assets->read("manifest.json");
    if (!text) return;
    auto const doc = Json::parse(*text, nullptr, false, true);
    if (!doc.contains("header") || !doc["header"].is_object()) return;
    auto const& header = doc["header"];
    if (header.contains("uuid") && header["uuid"].is_string()) uuid = ps::lowerAscii(header["uuid"].get<std::string>());
    auto get = [&](char const* key) {
        auto value = header.contains(key) && header[key].is_string() ? flatten(header[key]) : std::string{};
        return value.starts_with("pack.") ? std::string{} : value;
    };
    if (auto title = get("name"); !title.empty()) row.title = std::move(title);
    row.description = get("description");
}
} // namespace

std::string flatten(Json const& value) {
    std::string text, clean;
    appendText(value, text, 0);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text.compare(i, 2, "\xC2\xA7") == 0 && i + 2 < text.size()) i += 2;
        else clean += text[i];
    }
    for (size_t at = 0; (at = clean.find("\n ", at)) != std::string::npos;) clean.erase(at + 1, 1); // "\n§7 text"
    return clean;
}

Snapshot Index::refresh(std::stop_token stop) {
    auto const folder = folderpacks::folder();
    auto files = ps::list(folder, ps::Mode::Catalog, stop);
    if (!files.ok) return {};
    constexpr size_t kCacheRows = 1024;
    constexpr size_t kCacheBytes = 4u << 20; // 仅缓存标题、说明和 UUID；不保留 ZIP 或解析树
    size_t budget = kCacheBytes;
    decltype(previous) next;
    Snapshot snapshot;
    snapshot.skipped = std::move(files.skipped);
    snapshot.rows.reserve(files.ordered.size());
    for (auto const& e : files.ordered) {
        if (stop.stop_requested()) return {};
        auto& src = files.sources.at(e.name);
        auto const path = src.revision ? ps::fs::path{} : folder / ps::fromUtf8(e.name);
        auto const raw = sourceStamp(src, path);
        auto const found = previous.find(e.name);
        Metadata item;
        if (raw && found != previous.end() && found->second.sourceStamp == raw
            && found->second.row.javaEdition == src.javaEdition) {
            item = found->second;
            if (item.preview) src.assets = item.preview;
            ++snapshot.reused;
        } else {
            // 热开命中时，基岩版目录包不必逐包创建 PreviewDir；Java 目录复用已解析的覆盖层。
            if (!src.assets) src.assets = ps::directory(path, ps::Mode::Preview);
            item.sourceStamp = raw;
            item.row.name = e.name;
            ps::applyOverlays(src, ps::Mode::Preview);
            describe(src, item.row, item.uuid);
            if (!src.revision && src.javaEdition) item.preview = src.assets;
        }
        item.row.on = e.on;
        // 即使说明未变，独立替换 pack.png 也必须触发缩略图失效。
        item.row.stamp = stamp(src, path, raw);
        if (!item.uuid.empty()) snapshot.ids.insert(item.uuid);
        auto const cost = e.name.size() * 2 + item.row.title.size() + item.row.description.size() + item.row.oldVersion.size() + item.uuid.size();
        if (next.size() < kCacheRows && cost <= budget) {
            budget -= cost;
            next.emplace(e.name, item);
        }
        snapshot.rows.push_back(std::move(item.row));
    }
    if (stop.stop_requested()) return {};
    previous.swap(next);
    snapshot.ok = true;
    return snapshot;
}

void setChecker(Checker checker) {
    std::lock_guard lock(gCheckerMutex);
    gChecker = std::move(checker);
}

std::shared_ptr<java::PackCheck const> Checks::get(std::string const& name, std::stop_token stop) {
    Checker checker;
    {
        std::lock_guard lock(gCheckerMutex);
        checker = gChecker;
    }
    if (!checker) return {};
    auto const source = ps::locate(folderpacks::folder() / ps::fromUtf8(name), ps::Mode::Game);
    if (!source || !source->assets) return {};
    if (auto const it = mDone.find(name); source->revision && it != mDone.end() && it->second.first == source->revision) return it->second.second;
    auto found = checker(*source->assets, stop);
    if (!found) return {};
    auto result = std::make_shared<java::PackCheck const>(std::move(*found));
    if (source->revision) mDone.insert_or_assign(name, std::pair{source->revision, result});
    return result;
}

Snapshot scan(std::stop_token stop) { return Index{}.refresh(stop); }

std::optional<std::string> icon(std::string const& name, std::uint64_t expected) {
    auto const path = ps::fromUtf8(name);
    if (name.empty() || path != path.filename() || path == "." || path == "..") return {};
    auto const full = folderpacks::folder() / path;
    auto const source = ps::locate(full, ps::Mode::Preview);
    if (!source) return {};
    if (stamp(*source, full, sourceStamp(*source, full)) != expected) return {};
    return source->assets->read(source->javaEdition ? "pack.png" : "pack_icon.png");
}
} // namespace tessera::game::catalog
