#include "ui/MenuWork.h"
#include "core/java/Thumbnail.h"
#include "ui/MenuMetrics.h"
#include "ui/UiCommon.h"
#include "game/FolderPacks.h"
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>
#include <utility>

namespace tessera::ui::menubridge {
namespace {
using Id = std::uint64_t;
using Image = std::shared_ptr<java::Image const>;
using Ids = std::set<std::string>;
constexpr size_t kJobs = 48;             // 限制快速滚动时可排队的可见行数
constexpr size_t kImageSlots = 128;      // 128 × 128 RGBA 缩略图至多 8 MiB
constexpr int kThumbnail = 128;
constexpr size_t kGlobalBytes = 16u << 20;

struct Job {
    Id session{};
    std::string name;
    Id stamp{};
    bool global{};
    std::string png;
};
struct Entry { Image image; Id age{}; };
using Key = std::tuple<bool, std::string, Id>;
struct Work {
    std::mutex lock;
    std::condition_variable_any wake;
    Id sequence{}, session{}, globalRequest{}, tick{};
    bool scan{}, failure{}, idsRequested{}, explorer{};
    std::stop_source cancel;
    std::optional<game::catalog::Snapshot> local;
    std::optional<GlobalPage> global;
    std::shared_ptr<Ids const> ids;
    std::optional<Apply> apply;
    std::deque<Job> jobs;
    std::deque<std::string> icons;
    std::deque<Checked> checks; // still to look through, after everything the window waits for
    std::vector<Checked> checked;
    size_t bytes{};
    std::map<Key, Entry> results;
    std::jthread worker;
};
Work work;

Image decode(std::string const& bytes) {
    if (bytes.empty()) return std::make_shared<java::Image>();
    menumetrics::Scope timer{"decode"};
    auto decoded = java::decodeMenuPng(bytes);
    if (!decoded) return std::make_shared<java::Image>();
    if (decoded->width <= kThumbnail && decoded->height <= kThumbnail)
        return std::make_shared<java::Image>(std::move(*decoded));
    auto image = std::make_shared<java::Image>();
    image->width = image->height = kThumbnail;
    image->pixels.reserve(kThumbnail * kThumbnail);
    for (int y = 0; y != kThumbnail; ++y)
        for (int x = 0; x != kThumbnail; ++x)
            image->pixels.push_back(decoded->at(x * decoded->width / kThumbnail, y * decoded->height / kThumbnail));
    return image;
}

// 缓存只在工作线程访问。全局图标由游戏读取，用字节指纹而非 UUID 判断是否变更。
class Thumbnails {
    std::map<std::tuple<bool, std::string, Id>, Entry> cache;
    Id clock{};
public:
    Image get(Job const& job) {
        Id const stamp = job.global ? java::stampMix(1469598103934665603ull, job.png.data(), job.png.size()) : job.stamp;
        auto const key = std::tuple(job.global, job.name, stamp);
        auto found = cache.find(key);
        if (found != cache.end()) { found->second.age = ++clock; return found->second.image; }
        auto result = job.global ? decode(job.png) : decode(game::catalog::icon(job.name, job.stamp).value_or(""));
        if (result->empty()) return result;
        if (cache.size() >= kImageSlots)
            cache.erase(std::ranges::min_element(cache, {}, [](auto const& p) { return p.second.age; }));
        cache.emplace(key, Entry{result, ++clock});
        return result;
    }
};

void scanFolder(game::catalog::Index& index, Id session, std::stop_token token) {
    menumetrics::Scope timer{"catalog"};
    game::catalog::Snapshot snapshot;
    try { snapshot = index.refresh(token); }
    catch (std::exception const& e) { log::warn("读取材质包目录失败：{}", e.what()); }
    auto ids = std::make_shared<Ids const>(std::move(snapshot.ids));
    std::deque<Checked> checks;
    for (auto const& row : snapshot.rows) checks.push_back({row.name, row.stamp, {}});
    std::lock_guard lock(work.lock);
    if (token.stop_requested() || work.session != session) return;
    work.ids = std::move(ids);
    work.idsRequested = false;
    if (session) {
        work.local = std::move(snapshot);
        work.checks = std::move(checks);
    }
}

void run(std::stop_token stop) {
    Thumbnails cache;
    game::catalog::Index index;
    game::catalog::Checks checks;
    for (;;) {
        std::unique_lock lock(work.lock);
        work.wake.wait(lock, stop, [] { return work.scan || work.explorer || !work.jobs.empty() || !work.checks.empty(); });
        if (stop.stop_requested()) return;
        if (std::exchange(work.explorer, false)) {
            lock.unlock();
            auto const path = game::folderpacks::folder();
            ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            continue;
        }
        if (std::exchange(work.scan, false)) {
            auto const id = work.session;
            auto token = work.cancel.get_token();
            lock.unlock();
            scanFolder(index, id, token);
            continue;
        }
        if (work.jobs.empty()) {
            auto check = std::move(work.checks.front());
            work.checks.pop_front();
            auto const id = work.session;
            auto token = work.cancel.get_token();
            lock.unlock();
            try { check.found = checks.get(check.name, token); }
            catch (std::exception const& e) { log::warn("检查材质包 {} 失败：{}", check.name, e.what()); }
            lock.lock();
            if (check.found && id == work.session) work.checked.push_back(std::move(check));
            continue;
        }
        auto job = std::move(work.jobs.front());
        work.jobs.pop_front();
        work.bytes -= job.png.size();
        lock.unlock();
        Image value;
        try { value = cache.get(job); }
        catch (std::exception const& e) {
            log::warn("读取材质包图标失败：{}", e.what());
            value = std::make_shared<java::Image>();
        }
        lock.lock();
        if (job.session == work.session) work.results[{job.global, job.name, job.stamp}] = {std::move(value), ++work.tick};
    }
}

void reset() {
    work.cancel.request_stop();
    work.local.reset();
    work.global.reset();
    work.session = work.globalRequest = 0;
    work.scan = false;
    work.jobs.clear();
    work.icons.clear();
    work.checks.clear();
    work.checked.clear();
    work.results.clear();
    work.bytes = 0;
}

void scheduleScan() {
    if (!work.worker.joinable()) work.worker = std::jthread(run);
    work.cancel = std::stop_source{};
    work.scan = true;
    work.wake.notify_one();
}
} // namespace

Id start() {
    std::lock_guard lock(work.lock);
    reset();
    work.ids.reset();
    work.session = ++work.sequence;
    scheduleScan();
    return work.session;
}
void stop() {
    std::lock_guard lock(work.lock);
    reset();
    // 开局提示可能已请求 UUID 后被快速开关打断，不能让它一直等不到结果。
    if (work.idsRequested && !work.ids && work.worker.joinable()) scheduleScan();
}
void shutdown() {
    {
        std::lock_guard lock(work.lock);
        work.idsRequested = false;
        reset();
    }
    if (work.worker.joinable()) {
        work.worker.request_stop();
        work.wake.notify_all();
        work.worker.join();
    }
    std::lock_guard lock(work.lock);
    work.apply.reset();
    work.failure = false;
    work.ids.reset();
}
bool active(Id session) {
    std::lock_guard lock(work.lock);
    return session && work.session == session;
}
void requestGlobal() {
    std::lock_guard lock(work.lock);
    work.globalRequest = work.session;
}
void requestExplorer() {
    std::lock_guard lock(work.lock);
    work.explorer = true;
    work.wake.notify_one();
}
Id takeGlobalRequest() {
    std::lock_guard lock(work.lock);
    return std::exchange(work.globalRequest, 0);
}
void publishGlobal(Id session, std::vector<packscreen::GlobalPack> packs, bool ok) {
    std::lock_guard lock(work.lock);
    if (session && session == work.session) work.global = GlobalPage{std::move(packs), ok};
}
std::optional<GlobalPage> takeGlobal() {
    std::lock_guard lock(work.lock);
    return std::exchange(work.global, std::nullopt);
}
std::optional<game::catalog::Snapshot> takeLocal() {
    std::lock_guard lock(work.lock);
    return std::exchange(work.local, std::nullopt);
}

std::vector<Checked> takeChecks() {
    std::lock_guard lock(work.lock);
    return std::exchange(work.checked, {});
}

Image image(std::string const& name, Id stamp, bool global) {
    std::lock_guard lock(work.lock);
    Key key{global, name, stamp};
    if (auto it = work.results.find(key); it != work.results.end()) {
        it->second.age = ++work.tick;
        return it->second.image;
    }
    if (!work.session || work.jobs.size() + work.icons.size() >= kJobs) return {};
    if (work.results.size() >= kImageSlots) {
        auto victim = std::ranges::min_element(work.results, {}, [](auto const& row) {
            return row.second.image ? row.second.age : UINT64_MAX;
        });
        if (!victim->second.image) return {};
        work.results.erase(victim);
    }
    work.results.emplace(std::move(key), Entry{{}, ++work.tick});
    if (global) work.icons.push_back(name);
    else {
        work.jobs.push_back({work.session, name, stamp, false, {}});
        work.wake.notify_one();
    }
    return {};
}
bool takeIconRequest(Id& session, std::string& uuid) {
    std::lock_guard lock(work.lock);
    if (!work.session || work.icons.empty() || work.bytes >= kGlobalBytes) return false;
    session = work.session;
    uuid = std::move(work.icons.front());
    work.icons.pop_front();
    return true;
}
void publishIcon(Id session, std::string uuid, std::string png) {
    std::lock_guard lock(work.lock);
    if (!session || work.session != session) return;
    if (png.size() > kGlobalBytes - work.bytes) {
        if (work.bytes != 0 && png.size() <= kGlobalBytes) {
            work.icons.push_front(std::move(uuid));
            return;
        }
        std::string{}.swap(png);
    }
    work.bytes += png.size();
    work.jobs.push_back({session, std::move(uuid), 0, true, std::move(png)});
    work.wake.notify_one();
}
void requestFolderIds() {
    std::lock_guard lock(work.lock);
    work.idsRequested = true;
    if (work.session) return;
    work.ids.reset();
    scheduleScan();
}
std::shared_ptr<Ids const> folderIds() {
    std::lock_guard lock(work.lock);
    return work.ids;
}
void publishApply(Apply transaction) {
    std::lock_guard lock(work.lock);
    work.apply = std::move(transaction);
}
bool takeApply(std::vector<std::string>& order, bool& changed, std::vector<std::string>& copy, bool& move,
               std::map<std::string, std::string>& subpacks) {
    std::lock_guard lock(work.lock);
    if (!work.apply) return false;
    order = std::move(work.apply->order);
    changed = work.apply->changed;
    copy = std::move(work.apply->copy);
    move = work.apply->move;
    subpacks = std::move(work.apply->subpacks);
    work.apply.reset();
    return true;
}
void failGraphics() {
    std::lock_guard lock(work.lock);
    work.failure = true;
}
bool takeGraphicsFailure() {
    std::lock_guard lock(work.lock);
    return std::exchange(work.failure, false);
}
bool pending() {
    std::lock_guard lock(work.lock);
    return work.apply.has_value() || work.failure;
}
} // namespace tessera::ui::menubridge
