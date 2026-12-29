#pragma once

#include <imgui.h>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace tessera::ui::menu {
struct Pack {
    std::string id, name, title, description;
    std::uint64_t stamp{};
    bool java{}, inFolder{}, javaEdition{}, onlyJava{};
    std::string oldVersion{}; // made for an older Minecraft: the version it is for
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
    // An older pack about to be switched on, until the player says yes or no.
    struct {
        std::string name; // empty: nothing asked
        size_t      to{}; // its place in the switched-on list
    } confirm;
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
void confirmEnable(bool yes); // the answer to view.confirm
std::string filled(char const* text, std::initializer_list<std::string_view> values); // puts them where the text has {}
bool canCopy();
} // namespace tessera::ui::menu
