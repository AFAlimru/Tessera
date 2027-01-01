// Tessera - Windows/LeviLamina game layer.
#pragma once

#include <filesystem>

#include <cstdint>
#include <array>
#include <string>
#include <string_view>
#include <vector>

class Block;

namespace ll::io {
class Logger;
}

namespace tessera::game {

// Install / remove all game hooks. Safe to call once each.
// dataDir: the mod's data folder (caches).
bool install(ll::io::Logger& logger, std::filesystem::path const& dataDir);
void uninstall();
// Switched off, as LeviLamina does first thing when the game closes: ends the work on other threads and waits
// for it (milliseconds), since a bake reads what the game takes down next. The hooks stay.
void pause();
void resume();

// Reload resource packs without leaving the world (what F3+R does). Main thread.
void requestHotReload();
// Does some rule give this block ("minecraft:x") its own shape when drawn as an item?
bool blockHasItemShape(std::string const& blockName);
// Some rule names this block (a pack changes how it looks).
bool blockHasRules(std::string const& blockName);

// Detailed diagnostic logs (rule hits, 3D shapes, textures): only with data/debug.txt next to
// the mod, so a player's log is not flooded.
bool debugLogging();

// Forget cached per-block rule results (e.g. a state provider was added).
void invalidateCaches();

// Rebuild every chunk mesh at the next coordinator tick (any thread).
void requestChunkRebuild();

// Monotonic counter changed whenever the rule snapshot changes (API 4).
std::uint64_t rulesRevision();
// Thread-local switch for another mod's private BlockTessellator bake: skip Tessera's
// UV/geometry rules in tessellateInWorld/tessellateBlockInWorld while it is set.
void setBlockRulesSuppressed(bool suppressed);

// Direct visual query (API 5): resolve a Bedrock block name + state JSON through the
// same rules the renderer uses. Faces are in canvas order -X,+X,-Y,+Y,-Z,+Z.
struct BlockFaceVisual {
    std::uint8_t  face{};
    std::uint8_t  tint{};      // 0 keep, 1 none, 2 color
    std::uint32_t tintRgba{0xFFFFFFFF};
    std::string   texture;
};
struct BlockQuadVisual {
    std::array<float, 12> pos{};
    std::array<float, 8>  uv{};
    std::array<float, 3>  normal{};
    std::uint32_t         tintRgba{0xFFFFFFFF};
    std::int8_t           dir{-1}, cull{-1}, tint{-1};
    std::uint8_t          shade{1}, cutout{0}, translucent{0};
    std::string           texture;
};
struct BlockVisual {
    std::vector<BlockFaceVisual> faces;
    std::vector<BlockQuadVisual> geometry;
    bool                         cutout{false};
    bool                         translucent{false};
};
// The block of a name ("minecraft:" may be left out) in the state given as a JSON object, or its
// default state when that is empty; null when there is no such block.
Block const* findBlock(std::string_view blockName, std::string_view statesJson);
bool resolveBlockVisual(std::string_view blockName, std::string_view statesJson, BlockVisual& out);

// A line in the chat area. Main thread.
void chat(std::string const& text);

} // namespace tessera::game
