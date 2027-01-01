#pragma once

#include "core/java/PackCheck.h"
#include "ui/PackScreen.h"

#include <imgui.h>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace tessera::ui::menu {
struct Pack {
    std::string id, name, title, description;
    std::uint64_t stamp{};
    bool java{}, inFolder{}, javaEdition{}, onlyJava{};
    std::string oldVersion{}; // made for an older Minecraft: the version it is for
    std::shared_ptr<java::PackCheck const> check{}; // once it was looked through
    std::vector<packscreen::SubPack> subpacks{}; // a global pack's forms, one of which is in use
    std::string subpack{}, subpackBefore{};      // by folder; empty: the game picks
    bool faulty() const { return check && check->count(); }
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
    bool notSaved{}; // the last press of done could not write the list down
    // The global pack whose form is being picked.
    struct {
        std::string id; // empty: none
        std::string folder;
    } options;
    // A pack with errors about to be switched on, until the player says yes or no.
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
std::string faults(Pack const& pack); // what the check found, a line for each kind
std::string filled(char const* text, std::initializer_list<std::string_view> values); // puts them where the text has {}
bool canCopy();
} // namespace tessera::ui::menu
