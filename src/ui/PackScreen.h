// Tessera - the Java pack screen: Tessera's own window (ImGui overlay) for the packs of
// mods/Tessera/resourcepacks/, laid out like Java's resource pack screen.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace tessera::ui::packscreen {

// A pack of the game's global resource packs, as the window shows it (read only there).
struct GlobalPack {
    std::string id;             // pack UUID
    std::string name, description;
    std::string iconPng;        // pack_icon.png, may be empty
    bool        on   = false;   // in the global stack
    bool        java = false;   // has Java-format files (assets/minecraft), which Tessera reads only from its own folder
    bool        inFolder = false; // Tessera's folder has the pack too
    bool        onlyJava = false; // nothing else in it: the game itself has no use for it
};
// Loads the language and size picked in the window ("packScreenLanguage", "packScreenScale" in
// settings.json), if they were.
void init(std::filesystem::path const& settingsFile);
// The game's language code ("zh_TW", "zh_CN", "en_US"...), followed until one is picked in the window.
void setLanguage(std::string const& code);
int  language(); // 0 Traditional Chinese, 1 Simplified Chinese, 2 English, 3 Japanese
// Main thread, before open(): the global packs, switched-on ones top first.
void setGlobalPacks(std::vector<GlobalPack> packs);
// Main thread: true once after Done changed the global packs (ids of the switched-on ones, top
// first). Handed over only after the window let go of the game's graphics; the caller applies
// the stack, which reloads the resources.
bool takeGlobalOrder(std::vector<std::string>& ids);
// Main thread: true once after one of the buttons that bring global packs with Java files to
// Tessera's folder (their ids, top first; move: the originals are to go), when the window let go
// of the game's graphics. The caller copies them and reloads, once. Ask before takeGlobalOrder:
// what that gives belongs to the same reload.
bool takeCopyRequest(std::vector<std::string>& ids, bool& move);
// Testing aid: press one of those buttons.
void testCopy(bool move);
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

// Show the "global resource packs (experimental)" button.
void setGlobalPacksButton(bool show);
// Main thread: true once after that button was pressed (open the global pack form then).
bool takeGlobalFormRequest();

} // namespace tessera::ui::packscreen
