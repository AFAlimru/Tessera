// Tessera - what Tessera Studio reads back from the game (its "in-game check" tab).
//
// Files in the mod's data folder, each replaced whole (written to a .tmp, then renamed):
//   studio_status.json  the game is running, in a world or not, loading or not
//   studio_report.json  the last load: what was taken in (rules, tiles, icons) and the warnings
//                       and errors Tessera logged while loading
//   studio_pick.json    the block the player looked at when pressing F3+S, as Java names
// Studio -> game still goes through studio_reload.txt (Engine.cpp).
#pragma once

#include <cstddef>
#include <filesystem>

#include <nlohmann/json_fwd.hpp>

namespace ll::io {
class Logger;
}

namespace tessera::game::studiolink {

inline constexpr int kLinkVersion = 1; // Studio checks this before reading the rest

// Catches Tessera's warnings and errors from now on; the game's first load is the first report.
void init(ll::io::Logger& logger, std::filesystem::path const& dataDir);

// A new load: earlier counts and problems are dropped, but for a "quick" update, which keeps what
// it does not work out again. Any thread.
// unlessLoading: keep the load under way (a pack-stack change inside Tessera's own reload).
void beginLoad(char const* reason, bool unlessLoading = false);
// A number for the report ("rules", "java_rules", "ctm_rules", ...). Any thread.
void count(char const* key, size_t n);
// An atlas is being built: the packs are really read now. A start or a pack change that never gets
// here (nothing is built in the menu) does not count as loading. Any thread.
void work();
// The rules are in place, or the load ended without them; the report is written once the logging
// after it has gone quiet.
void loaded();

// Once a frame (main thread).
void tick(bool inWorld);

// The block looked at (Engine.cpp builds it).
void writePick(nlohmann::json const& pick);

} // namespace tessera::game::studiolink
