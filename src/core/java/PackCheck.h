// Looks through one Java pack for what would show wrong: files that cannot be read, and models and
// pictures its blocks and items ask for that nobody has. Reads files only; nothing is baked.
#pragma once

#include "core/java/JavaPack.h"

#include <cstddef>
#include <functional>
#include <set>
#include <stop_token>
#include <string>

namespace tessera::java {

struct PackCheck {
    bool                  oldLayout = false; // its pictures lie where Minecraft 1.12 and older had them: none are used
    std::set<std::string> unreadable;        // files, by their path under assets/minecraft/
    std::set<std::string> models;            // models that are missing
    std::set<std::string> textures;          // pictures that are missing
    std::size_t count() const { return std::size_t(oldLayout) + unreadable.size() + models.size() + textures.size(); }
};

struct PackCheckOptions {
    Assets const*                           vanilla = nullptr; // the player's Java jar, if any
    std::function<bool(std::string const&)> usesBlock;         // whether Tessera draws this Java block; unset: all
    // Whether the game has a picture for this Java name ("block/stone"); unset: missing ones are not told.
    std::function<bool(std::string const&)> hasTexture;
};

// Empty when stopped before the end.
std::optional<PackCheck> checkPack(Assets const& pack, PackCheckOptions const& options, std::stop_token stop = {});

} // namespace tessera::java
