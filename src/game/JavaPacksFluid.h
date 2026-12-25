#pragma once

#include <optional>
#include <string>

namespace ll::io {
class Logger;
}

namespace tessera::game::javapacks::fluid {

void setLog(ll::io::Logger* logger);
std::optional<std::string> texture(std::string const& bedrockPath);
bool flowSidesMiddle(bool lava);

} // namespace tessera::game::javapacks::fluid
