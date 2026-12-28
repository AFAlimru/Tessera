#pragma once

#include <imgui.h>
#include <cstdint>
#include <string>
#include <vector>

namespace tessera::ui::menu {
struct Pack {
    std::string id, name, title, description;
    std::uint64_t stamp{};
    bool java{}, inFolder{}, javaEdition{}, onlyJava{};
};
enum class Status { Pending, Checking, Ready, Failed };
struct Page {
    std::vector<Pack> off, on;
    std::vector<std::string> before;
    Status status = Status::Pending;
    bool hasJava{};
};
struct View {
    Page local, global;
    std::string skipped;
    int tab{};
    bool help{}, requestedGlobal{};
    Page& page() { return tab ? global : local; }
    bool editable() { return page().status == Status::Ready; }
};
extern View view; // 仅渲染线程访问

void render();
void drawLists(ImVec2 min, ImVec2 max, bool readOnly = false);
void releaseTextures();
void prepareTextures();
void finish(bool apply, bool copy = false, bool move = false);
void openFolder();
bool canCopy();
} // namespace tessera::ui::menu
