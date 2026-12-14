// Tessera - a screen over the game while resource packs reload (Java's loading overlay), made
// from the game's own modal progress screen. Can be switched off (data/settings.json).
#pragma once

#include <filesystem>
#include <string>

namespace ll::io {
class Logger;
}

namespace tessera::game::loading {

// Reads data/settings.json ("loadingScreen", on unless false).
void init(ll::io::Logger& logger, std::filesystem::path const& dataDir);

bool enabled();
void setEnabled(bool on); // saved to data/settings.json

// The game's language code ("zh_TW"...), for the screen's text.
void setLanguage(std::string const& code);

// Main thread. Puts the screen up; false when it is off or cannot be shown (reload at once then).
bool show();
// Main thread, every frame after show(): true once the screen has been drawn, so the reload
// that freezes the game for a while starts with it on screen.
bool drawn();
// Main thread. 0..1, the bar under the text.
void setProgress(float progress);
// Main thread. Takes the screen down (nothing when it is not up).
void hide();
bool showing();

} // namespace tessera::game::loading
