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

// 图形窗口的全局包按需收集器；窗口打不开时改用只列 Tessera 文件夹的表单。
void pollGlobal();
void resetGlobal();
void requestForm();
void noticeJavaFiles();

void apply(StackData const& data, Ids const& order, bool changed, Ids const& copy, bool move = false);
bool copying();
void pollCopy();
void stopCopy();

int installForms();
void uninstallForms();
bool formShown();
void showForm();

} // namespace tessera::game::packmenu::detail
