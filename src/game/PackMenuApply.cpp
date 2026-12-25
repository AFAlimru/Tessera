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

#include <atomic>
#include <exception>
#include <format>
#include <fstream>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <utility>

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

void setGlobal(IMinecraftGame& game, StackData const& data, Ids const& order) {
    auto const json = serialise(data, order);
    RepoPtr repo{Bedrock::NonOwnerPointer<IResourcePackRepository const>(game.getResourcePackRepository())};
    auto stack = ResourcePackStack::deserialize(json, repo, std::nullopt);
    if (!stack) {
        ui::log::error("游戏无法构建全局包栈，未覆盖配置");
        return;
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
    if (!out) return ui::log::warn("保存全局包顺序失败，保留原配置");
    std::filesystem::rename(tmp, data.file);
}

// 在更改游戏包栈之前取出源路径。工作线程只拿路径与字符串。
std::vector<folderpacks::Import> sources(StackData const& data, Ids const& copy) {
    std::vector<folderpacks::Import> list;
    for (auto const& id : copy) {
        try {
            auto const& entry = data.byId.at(id);
            auto pack = entry.pack.lock();
            if (!pack || !pack->mImpl.get()->mPack.get()->mAccessStrategy) {
                ui::log::warn("复制时资源包已失效：{}", entry.name);
                continue;
            }
            auto& access = *pack->mImpl.get()->mPack.get()->mAccessStrategy;
            std::string const path = access.getPackLocation().mPath->value;
            if (path.empty()) {
                ui::log::warn("资源包没有磁盘路径：{}", entry.name);
                continue;
            }
            list.push_back({std::filesystem::path{std::u8string(path.begin(), path.end())}, entry.name, entry.subpack});
        } catch (std::exception const& e) {
            ui::log::warn("获取资源包 {} 的复制路径失败：{}", id, e.what());
        }
    }
    return list;
}

// 同时只允许一次导入；importPacks 共用暂存目录，并在完成时写回文件夹顺序。
std::jthread gWorker;
std::atomic<bool> gDone{false};
int gCopied = 0;
int gRequested = 0;

void copyPacks(std::vector<folderpacks::Import> list) {
    try {
        gCopied = folderpacks::importPacks(list);
    } catch (std::exception const& e) {
        ui::log::error("导入材质包失败：{}", e.what());
        gCopied = 0;
    }
    gDone.store(true, std::memory_order_release);
}

void reportCopy() {
    if (gCopied >= gRequested) return;
    int const failed = gRequested - gCopied;
    chat(std::vformat(
        tr("Tessera：複製了 {} 個材質包，{} 個失敗（原因在記錄檔）",
           "Tessera：复制了 {} 个材质包，{} 个失败（原因在日志里）",
           "Tessera: copied {} pack(s), {} failed (see the log)"),
        std::make_format_args(gCopied, failed)
    ));
}

} // namespace

bool copying() { return gWorker.joinable(); }

void stopCopy() {
    if (gWorker.joinable()) gWorker.join();
    gDone.store(false, std::memory_order_relaxed);
}

void pollCopy() {
    if (!gDone.load(std::memory_order_acquire)) return;
    stopCopy();
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel()) return;
    reportCopy();
    requestHotReload();
}

void apply(StackData const& data, Ids const& order, bool changed, Ids const& copy) {
    auto client = ll::service::getClientInstance();
    if (!client || !client->getLevel() || copying()) return;
    auto list = sources(data, copy);
    if (changed) {
        try {
            setGlobal(client->getMinecraftGame(), data, order);
        } catch (std::exception const& e) {
            ui::log::error("应用全局包顺序失败：{}", e.what());
        }
    }
    if (!copy.empty()) {
        gRequested = static_cast<int>(copy.size());
        gCopied = 0;
        if (!list.empty()) {
            try {
                gWorker = std::jthread(copyPacks, std::move(list));
            } catch (std::exception const& e) {
                ui::log::error("启动导入任务失败：{}", e.what());
            }
        }
        if (copying()) {
            chat(tr("Tessera：正在複製材質包…", "Tessera：正在复制材质包…", "Tessera: copying packs..."));
            return; // 文件夹、全局顺序和复制共用 pollCopy 的一次重载。
        }
        reportCopy();
    }
    requestHotReload();
}

} // namespace detail
} // namespace tessera::game::packmenu
