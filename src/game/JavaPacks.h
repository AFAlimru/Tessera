// Tessera - Java-layout resource packs read in game (no conversion step).
#pragma once

#include <filesystem>
#include "core/java/JavaPack.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class ResourcePackManager;

namespace ll::io {
class Logger;
}

namespace tessera::game::javapacks {

// When the terrain atlas is built, the active packs are searched for Java assets
// (assets/minecraft/blockstates, models, textures). Their blocks are baked into
// images that are added to the atlas, and into rules (see rulesJson).
// cacheDir: where the last bake is kept (empty: no cache).
bool install(ll::io::Logger& logger, std::filesystem::path const& cacheDir);
void uninstall();

// The rules made from Java assets at the last terrain atlas build, in the
// state_textures.json format; empty when no active pack has Java assets.
std::string rulesJson();
// Baked PNG for a Java texture name ("tessera_java_..."), or empty when it is not in the atlas.
std::string texturePng(std::string const& name);

// For a quick update without rebuilding the atlas: the stack baked again now (rules and the
// images by texture name), leaving what the game uses as it is. Null when nothing is baked.
struct FreshBake {
    std::string                                  rules;
    std::unordered_map<std::string, std::string> pngs; // texture name -> PNG
};
std::optional<FreshBake> bakeFresh(ResourcePackManager& packs);
// Bakes the stack now, on any thread, so that the next terrain atlas build takes the result
// as it is instead of baking (the game is held while it builds the atlas). Call it just before
// a reload, with the packs as the reload will see them (Tessera's folder refreshed).
// progress: 0..1 as the bake goes, called on the baking thread.
void prebake(ResourcePackManager& packs, std::function<void(float)> const& progress);
// From now on a bake under way ends soon, by an exception. Any thread.
void cancelBakes(bool on = true); // false: bakes may run again
// Whether the packs could not be baked for the atlas since the last call.
bool takeBakeFailure();
// Serves these images under the old names (the atlas slots they were written into).
void adoptPixels(std::unordered_map<std::string, std::string> const& byOldName);

// Whether the active pack asks for liquid sides showing the middle of the flowing texture, like the
// top (its water_flow / lava_flow .mcmeta: "tessera": {"flow_sides": "middle"}).
bool flowSidesMiddle(bool lava);

// Baked images (atlas texture names) that a Java texture ("glass", "block/glass") was
// drawn into, for connected-texture rules naming textures a pack's model uses.
std::vector<std::string> bakedTexturesUsing(std::string const& javaTexture);

unsigned bakeThreads(); // threads to read and draw pack files on (JavaPacks.cpp, bakeThreadsFor)

// Item icons from the pack stack (and the player's Java client jar, when there is one),
// keeping what it loaded for as long as it lives. Use one while collecting icons.
class ItemSession {
public:
    explicit ItemSession(ResourcePackManager& packs);
    ~ItemSession();
    ItemSession(ItemSession&&) noexcept;
    ItemSession another() const; // the same packs, for another thread (one session: one thread)
    java::ItemIcons::Info      info(std::string const& model);
    std::optional<java::Image> icon(std::string const& model, std::vector<uint32_t> const& tints, bool flatOnly);
    std::optional<std::pair<java::Image, java::Image>> flatPbr(std::string const& model);
    std::optional<java::HandMesh> handMesh(std::string const& model, std::vector<uint32_t> const& tints);
    std::optional<java::HeldPose> heldPose(std::string const& model);
    std::optional<std::string> read(std::string const& path);
    std::optional<java::Image> texture(std::string const& path);
    std::optional<java::Image> packTexture(std::string const& path); // the packs' own only, not Java's
    // Item definitions (assets/minecraft/items/x.json) of the Java client jar: path and text.
    std::vector<std::pair<std::string, std::string>> vanillaDefinitions();

private:
    struct Impl;
    explicit ItemSession(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> mImpl;
};
} // namespace tessera::game::javapacks
