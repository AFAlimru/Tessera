// Tessera - the Java pack screen: Tessera's own window (ImGui overlay) for the packs of
// mods/Tessera/resourcepacks/, laid out like Java's resource pack screen.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace tessera::ui::packscreen {

// One of the forms a global pack comes in (its manifest's "subpacks").
struct SubPack {
    std::string folder, name;
};

// 全局页的轻量元数据。图标等到行可见再从主线程请求。
struct GlobalPack {
    std::string id;             // pack UUID
    std::string name, description;
    bool        on   = false;   // in the global stack
    bool        java = false;   // has Java-format files (assets/minecraft), which Tessera reads only from its own folder
    bool        inFolder = false; // Tessera's folder has the pack too
    bool        onlyJava = false; // nothing else in it: the game itself has no use for it
    std::vector<SubPack> subpacks;
    std::string subpack;        // the one in use, by its folder; empty: the game picks
};
// Loads the language and size picked in the window ("packScreenLanguage", "packScreenScale" in
// settings.json), if they were.
void init(std::filesystem::path const& settingsFile);
// The game's language ("zh_TW"...), used until one is picked in the window.
void setLanguage(std::string const& code);
int  language(); // 0 Traditional Chinese, 1 Simplified Chinese, 2 English, 3 Japanese
// Testing aid: press the copy (or, with move, the move) button.
void testCopy(bool move = false);
// Testing aid: switch the first global pack on (or the first on one off) and press Done.
void testToggleGlobalAndApply(std::string const& nameContains = {});

// Main thread. Opens the window, setting up the overlay the first time it is wanted (nothing of
// it is hooked before); false when it cannot draw, so the caller can fall back to the form.
bool open();
// Any thread (ModMenuBE's button calls on the render thread): open on the next main-thread frame.
void requestOpen();
// Main thread: true once after requestOpen.
bool takeOpenRequest();
// Any thread. Closes without applying.
void close();
bool isOpen();

// Testing aid: switch the first switched-on pack off (or the first other one on) and press Done.
void testToggleAndApply();
void testShowTab(int tab);

} // namespace tessera::ui::packscreen
