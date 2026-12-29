#pragma once

#include "ui/PackScreen.h"

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace tessera::ui::menubridge {

// 主线程与菜单只交换值，绝不跨线程传递游戏资源指针。
std::uint64_t takeGlobalRequest();
bool active(std::uint64_t session);
void publishGlobal(std::uint64_t session, std::vector<packscreen::GlobalPack> packs, bool ok);
bool takeIconRequest(std::uint64_t& session, std::string& uuid);
void publishIcon(std::uint64_t session, std::string uuid, std::string png);
void requestFolderIds();
std::shared_ptr<std::set<std::string> const> folderIds();
bool takeGraphicsFailure();
bool takeApply(std::vector<std::string>& order, bool& changed, std::vector<std::string>& copy, bool& move,
               std::map<std::string, std::string>& subpacks);
void shutdown();

} // namespace tessera::ui::menubridge
