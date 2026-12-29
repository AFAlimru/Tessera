// Tessera - pictures of mobs, armour, chests and the like from Java packs, for Bedrock's own models.
// Most of them are laid out the same way in both games (MobTextures.inc); chests are turned.
#pragma once

#include "core/java/JavaPack.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tessera::entity {

using ReadFile = std::function<std::optional<std::string>(std::string const&)>;

// Every Bedrock texture that can come from a Java pack.
std::vector<std::string> mobTextures();
// The pack files a Bedrock texture ("textures/entity/cow/cow_v2", no extension) can be made from,
// pack paths; empty for textures Tessera leaves alone.
std::vector<std::string> mobTextureFiles(std::string const& bedrock);
// The texture from the pack's files; nullopt when the pack has none that fit. vanilla: a file of
// Bedrock's own resource packs, by path.
std::optional<java::Image> mobTexture(std::string const& bedrock, java::Assets const& packs, ReadFile const& vanilla);

} // namespace tessera::entity
