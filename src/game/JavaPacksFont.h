#pragma once

#include <string>

namespace ll::io {
class Logger;
}

namespace tessera::game::javapacks::font {

void setLog(ll::io::Logger* logger);
bool addsPage(std::string const& path);
bool page(std::string path, std::string& stream, bool loaded = true);

} // namespace tessera::game::javapacks::font
