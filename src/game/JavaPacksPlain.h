#pragma once

#include <optional>
#include <string>

namespace ll::io {
class Logger;
}

// Pictures both editions draw the same way under another name: breaking cracks, the grass and
// leaf colour maps, the sun and the moon. A Java pack's copy is handed to the game as it is.
namespace tessera::game::javapacks::plain {

void setLog(ll::io::Logger* logger);

// The PNG for a Bedrock texture path (with or without ".png"); nothing when no pack has one.
std::optional<std::string> texture(std::string const& bedrockPath);
// The green of a grass block as an item (R | G << 8 | B << 16), from the pack's colour map if it has one.
uint32_t itemGrass();

} // namespace tessera::game::javapacks::plain
