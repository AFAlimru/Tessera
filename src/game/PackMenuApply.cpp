#include "game/PackMenuInternal.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/PackMenu.h"
#include "ui/UiCommon.h"

#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/game/IMinecraftGame.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/resources/IResourcePackRepository.h"
#include "mc/resources/Pack.h"
#include "mc/resources/PackAccessStrategy.h"
#include "mc/resources/PackInstance.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/resources/ResourcePackStack.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <utility>
#include <vector>

namespace tessera::game::packmenu {

void logStacks(char const* when) {
    // 不遍历仓库、不去加载各包文件来判断栈是否变化。
    if (!debugLogging()) return;
    auto client = ll::service::getClientInstance();
    if (!client) return;
    auto& mgr = client->getMinecraftGame().getResourcePackManager();
    auto size = [](auto const& stack) { return stack ? stack->mStack->size() : 0; };
    std::shared_lock lock(*mgr.mFullStackAccess);
    ui::log::info("包栈 [{}]：全局 {}，世界 {}，合成 {}", when, size(mgr.mGlobalStack), size(mgr.mLevelStack), size(mgr.mFullStack));
}

namespace detail {
namespace {

using RepoPtr = Bedrock::NotNullNonOwnerPtr<IResourcePackRepository const>;

// 保留栈文件中的子包与版本。找不到条目时拒绝提交，不能误清空用户的栈。
std::string serialise(StackData const& data, Ids const& order) {
    auto out = nlohmann::ordered_json::array();
    for (auto const& id : order) {
        auto const& entry = data.byId.at(id);
        nlohmann::ordered_json item{{"pack_id", id}, {"version", entry.version}};
        if (!entry.subpack.empty()) item["subpack"] = entry.subpack;
        out.push_back(std::move(item));
    }
    return out.dump(2) + '\n';
}

// 世界内 setStack 不一定更新实际读取的合成栈，沿用游戏自己的合成逻辑。
void compose(ResourcePackManager& mgr, RepoPtr const& repo) {
    auto stack = ResourcePackStack::deserialize("[]", repo, std::nullopt);
    if (!stack || !mgr.mGlobalStack || !mgr.mLevelStack) return;
    mgr.composeFullStack(*stack, *mgr.mGlobalStack, *mgr.mLevelStack);
    if (stack->mStack->empty()) return;
    std::unique_lock lock(*mgr.mFullStackAccess);
    if (mgr.mFullStack) mgr.mFullStack->mStack->swap(*stack->mStack);
}

void orderNotSaved() {
    chat(tr("Tessera：全域資源的順序存不起來，重開遊戲後會變回原本的", "Tessera：全局资源的顺序存不起来，重开游戏后会变回原来的",
            "Tessera: the order of the global packs could not be saved; it is the old one again after a restart"));
}

bool setGlobal(IMinecraftGame& game, StackData const& data, Ids const& order) {
    std::string json;
    try {
        json = serialise(data, order);
    } catch (std::exception const& e) {
        ui::log::error("应用全局包顺序失败：{}", e.what());
        return false;
    }
    RepoPtr repo{Bedrock::NonOwnerPointer<IResourcePackRepository const>(game.getResourcePackRepository())};
    auto stack = ResourcePackStack::deserialize(json, repo, std::nullopt);
    if (!stack) {
        ui::log::error("游戏无法构建全局包栈，未覆盖配置");
        return false;
    }
    auto& mgr = game.getResourcePackManager();
    auto const count = stack->mStack->size();
    bool const set = mgr.setStack(std::move(stack), ResourcePackStackType::Global);
    ui::log::info("应用全局包栈：已选 {}，解析 {}，setStack={}", order.size(), count, set);
    try {
        auto& server = game.getServerResourcePackManager();
        if (&server != &mgr) {
            if (auto copy = ResourcePackStack::deserialize(json, repo, std::nullopt))
                server.setStack(std::move(copy), ResourcePackStackType::Global);
        }
    } catch (std::exception const& e) {
        ui::log::warn("同步本地服务端全局包栈失败：{}", e.what());
    }
    try {
        compose(mgr, repo);
    } catch (std::exception const& e) {
        ui::log::warn("合成资源包栈失败：{}", e.what());
    }
    auto tmp = data.file;
    tmp += ".tessera.tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << json;
    out.close();
    if (!out) {
        ui::log::warn("保存全局包顺序失败，保留原配置");
        orderNotSaved();
        return set;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, data.file, ec);
    if (ec) {
        ui::log::warn("保存全局包顺序失败，保留原配置：{}", ec.message());
        orderNotSaved();
    }
    return set;
}

// 一次复制/移动：给出要复制的包、成功与否、是否只有 Java 文件，以及完成时使用的全局顺序。
struct CopyJob {
    Ids ids; // 与 list 对齐
    std::vector<folderpacks::Import> list;
    std::vector<bool> done;
    std::vector<bool> onlyJava;
    StackData data;
    Ids order;
    bool changed{};
    bool move{};
    int asked{};
};

// 在更改游戏包栈之前取出源路径。工作线程只拿路径与字符串。
void collectSources(CopyJob& job, StackData const& data, Ids const& copy) {
    job.asked = int(copy.size());
    for (auto const& id : copy) {
        try {
            auto const& entry = data.byId.at(id);
            auto pack = entry.pack.lock();
            if (!pack || !pack->mImpl.get()->mPack.get()->mAccessStrategy) {
                ui::log::warn("复制时资源包已失效：{}", entry.name);
                continue;
            }
            auto& access = *pack->mImpl.get()->mPack.get()->mAccessStrategy;
            std::string path = access.getPackLocation().mPath->value;
            while (!path.empty() && (path.back() == '/' || path.back() == '\\')) path.pop_back();
            if (path.empty()) {
                ui::log::warn("资源包没有磁盘路径：{}", entry.name);
                continue;
            }
            job.ids.push_back(id);
            job.list.push_back({std::filesystem::path{std::u8string(path.begin(), path.end())}, entry.name, entry.subpack});
        } catch (std::exception const& e) {
            ui::log::warn("获取资源包 {} 的复制路径失败：{}", id, e.what());
        }
    }
}

// 同时只允许一次导入；importPacks 共用暂存目录，并在完成时写回文件夹顺序。
std::jthread gWorker;
std::atomic<bool> gDone{false};
std::unique_ptr<CopyJob> gJob;

void copyPacks(CopyJob& job) {
    job.done.assign(job.list.size(), false);
    job.onlyJava.assign(job.list.size(), false);
    try {
        // 原包还在的时候先看它是否只有 Java 文件；移动成功后原包就没了。
        for (size_t i = 0; i < job.list.size(); ++i) job.onlyJava[i] = folderpacks::onlyJavaFiles(job.list[i].source);
        job.done = folderpacks::importPacks(job.list);
    } catch (std::exception const& e) {
        ui::log::error("导入材质包失败：{}", e.what());
        job.done.assign(job.list.size(), false);
    }
}

void reportCopied(int copied, int asked) {
    if (copied >= asked) return;
    int const failed = asked - copied;
    chat(std::vformat(
        tr("Tessera：{} 個材質包已放進資料夾，{} 個失敗（原因在記錄檔）",
           "Tessera：{} 个资源包已放进文件夹，{} 个失败（原因在日志里）",
           "Tessera: {} pack(s) are in the folder, {} failed (see the log)"),
        std::make_format_args(copied, failed)
    ));
}

void reportOriginalsLeft(int count) {
    chat(std::vformat(
        tr("Tessera：{} 個材質包已放進資料夾，但原本的檔案刪不掉（原因在記錄檔）",
           "Tessera：{} 个资源包已放进文件夹，但原来的文件删不掉（原因在日志里）",
           "Tessera: {} pack(s) are in the folder, but the original files could not be deleted (see the log)"),
        std::make_format_args(count)
    ));
}

// 移动成功后的原包在单独的工作线程里删，主线程不碰磁盘；失败数量在 pollCopy() 里提示。
std::jthread gRemover;
std::mutex gRemoveMutex;
std::condition_variable_any gRemoveWake;
std::deque<std::filesystem::path> gRemoveQueue;
std::atomic<int> gNotRemoved{0};

void removeLoop(std::stop_token stop) {
    for (;;) {
        std::filesystem::path source;
        {
            std::unique_lock lock(gRemoveMutex);
            gRemoveWake.wait(lock, stop, [] { return !gRemoveQueue.empty(); });
            if (stop.stop_requested()) return;
            source = std::move(gRemoveQueue.front());
            gRemoveQueue.pop_front();
        }
        int left = 0;
        try {
            if (!folderpacks::removeOriginal(source)) left = 1;
        } catch (std::exception const& e) {
            ui::log::warn("删除原来的资源包失败：{}", e.what());
            left = 1;
        }
        if (left) gNotRemoved.fetch_add(left, std::memory_order_relaxed);
    }
}

void queueRemoval(std::vector<std::filesystem::path> originals) {
    {
        std::lock_guard lock(gRemoveMutex);
        if (!gRemover.joinable()) gRemover = std::jthread(removeLoop);
        for (auto& p : originals) gRemoveQueue.push_back(std::move(p));
    }
    gRemoveWake.notify_all();
}

} // namespace

bool copying() { return gWorker.joinable(); }

void stopCopy() {
    if (gWorker.joinable()) gWorker.join();
    gDone.store(false, std::memory_order_relaxed);
    gJob.reset();
    {
        std::lock_guard lock(gRemoveMutex);
        gRemoveQueue.clear();
    }
    if (gRemover.joinable()) {
        gRemover.request_stop();
        gRemoveWake.notify_all();
        gRemover.join();
    }
    gNotRemoved.store(0, std::memory_order_relaxed);
}

void pollCopy() {
    if (int const n = gNotRemoved.exchange(0, std::memory_order_relaxed)) reportOriginalsLeft(n);
    if (!gDone.exchange(false, std::memory_order_acquire)) return;
    if (gWorker.joinable()) gWorker.join();
    auto job = std::move(gJob);
    if (!job) return;
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel()) { // 不在世界里：等回到世界再处理
        gJob = std::move(job);
        gDone.store(true, std::memory_order_release);
        return;
    }
    int const n = int(std::count(job->done.begin(), job->done.end(), true));
    reportCopied(n, job->asked);
    // 移走的，以及游戏用不上的（只有 Java 文件，会重复）：从全局资源里去掉。
    Ids order = job->order;
    std::vector<std::filesystem::path> originals;
    for (size_t i = 0; i < job->ids.size(); ++i) {
        if (!job->done[i] || !(job->move || job->onlyJava[i])) continue;
        std::erase(order, job->ids[i]);
        if (job->move) originals.push_back(job->list[i].source);
    }
    bool ok = true;
    if (job->changed || order != job->order) {
        try {
            ok = setGlobal(client->getMinecraftGame(), job->data, order);
        } catch (std::exception const& e) {
            ui::log::error("应用全局包顺序失败：{}", e.what());
            ok = false;
        }
    }
    if (!ok) {
        if (int const left = int(originals.size()); left > 0) reportOriginalsLeft(left);
        requestHotReload();
        return;
    }
    if (!originals.empty()) queueRemoval(std::move(originals));
    requestHotReload(); // 文件夹、全局顺序和复制共用一次重载
}

void apply(StackData const& data, Ids const& order, bool changed, Ids const& copy, bool move) {
    if (copying()) {
        // 上一个包还没处理完就再按：只会重复复制一份。
        if (!copy.empty())
            chat(tr("Tessera：還在處理材質包，請稍等…", "Tessera：还在处理资源包，请稍等…",
                    "Tessera: still busy with the packs, please wait..."));
        return;
    }
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel()) return;
    auto job = std::make_unique<CopyJob>();
    job->move = move;
    job->changed = changed;
    job->data = data;
    job->order = order;
    collectSources(*job, data, copy);
    if (copy.empty()) {
        if (changed) {
            try {
                setGlobal(client->getMinecraftGame(), data, order);
            } catch (std::exception const& e) {
                ui::log::error("应用全局包顺序失败：{}", e.what());
            }
        }
        requestHotReload();
        return;
    }
    if (job->list.empty()) {
        reportCopied(0, job->asked);
        if (changed) {
            try {
                setGlobal(client->getMinecraftGame(), data, order);
            } catch (std::exception const& e) {
                ui::log::error("应用全局包顺序失败：{}", e.what());
            }
        }
        requestHotReload();
        return;
    }
    gDone.store(false, std::memory_order_relaxed);
    gJob = std::move(job);
    chat(move ? tr("Tessera：正在移動材質包…", "Tessera：正在移动资源包…", "Tessera: moving packs...")
              : tr("Tessera：正在複製材質包…", "Tessera：正在复制资源包…", "Tessera: copying packs..."));
    gWorker = std::jthread([job = gJob.get()] {
        copyPacks(*job);
        gDone.store(true, std::memory_order_release);
    });
}

} // namespace detail
} // namespace tessera::game::packmenu
