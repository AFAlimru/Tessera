#pragma once

#include <optional>
#include <string>

namespace ll::io {
class Logger;
}

namespace tessera::game::javapacks::fluid {

void setLog(ll::io::Logger* logger);
std::optional<std::string> texture(std::string const& bedrockPath);
// How the pack's .mcmeta plays that texture; nullopt when the pack has none or it names no times.
struct Speed {
    int  ticks = 1; // each frame's
    bool blend = false;
};
std::optional<Speed> speed(std::string const& bedrockPath);
bool flowSidesMiddle(bool lava);

} // namespace tessera::game::javapacks::fluid
