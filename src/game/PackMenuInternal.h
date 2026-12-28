#pragma once

#include "ui/PackScreen.h"

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class IMinecraftGame;
class ResourcePack;

namespace tessera::game::packmenu::detail {

using GlobalPack = ui::packscreen::GlobalPack;
using Ids = std::vector<std::string>;

// 仅主线程持有，仓库刷新不会留下悬空指针；UI 只接收 GlobalPack 值。
struct PackInfo {
    std::array<int, 3> version{};
    std::string subpack;
    std::string name;
    std::weak_ptr<ResourcePack> pack;
};

struct StackData {
    std::filesystem::path file;
    std::unordered_map<std::string, PackInfo> byId;
};

std::filesystem::path stackFile(IMinecraftGame& game);
void followGameLanguage(); // main thread, before Tessera shows text
char const* tr(char const* hant, char const* hans, char const* en);

// 图形窗口与旧表单共用按需收集器。表单仅在实验开关启用时需要全局包。
void pollGlobal();
void resetGlobal();
void requestForm(bool global);
bool formPending();
void noticeJavaFiles();

void apply(StackData const& data, Ids const& order, bool changed, Ids const& copy, bool move = false);
bool copying();
void pollCopy();
void stopCopy();

int installForms();
void uninstallForms();
bool formShown();
void showForm(std::vector<GlobalPack> const& packs, StackData data = {});

} // namespace tessera::game::packmenu::detail
