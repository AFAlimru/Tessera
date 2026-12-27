#pragma once

#include <string_view>

namespace tessera {

// Whether the JSON text nests deeper than any real pack file does. Reading it is safe, but everything that
// walks or copies the result calls itself once per level, and a few ten thousand levels end the program.
inline bool nestsTooDeep(std::string_view json, int limit = 256) {
    int  depth  = 0;
    bool quoted = false;
    for (size_t i = 0; i < json.size(); ++i) {
        char const c = json[i];
        if (quoted) {
            if (c == '\\') ++i;
            else if (c == '"' || c == '\n') quoted = false;
        } else if (c == '"') quoted = true;
        else if (c == '[' || c == '{') {
            if (++depth > limit) return true;
        } else if (c == ']' || c == '}') --depth;
    }
    return false;
}

} // namespace tessera
