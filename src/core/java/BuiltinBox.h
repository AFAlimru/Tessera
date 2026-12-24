// How the built-in stand-ins for vanilla models (BuiltinShapes.cpp, BuiltinDecor.cpp) write their boxes.
#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdlib>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace tessera::java::detail {

using Vec = std::array<double, 3>;

struct Tilt {
    char   axis  = 0; // 0: not turned
    double angle = 0;
    Vec    origin{8, 8, 8};
    bool   rescale = false;
};

inline std::string_view dirName(char c) {
    switch (c) {
    case 'D': return "down";
    case 'U': return "up";
    case 'N': return "north";
    case 'S': return "south";
    case 'W': return "west";
    default: return "east";
    }
}

// A box. faces: "NSWE#side/c U#top/r90 D#bottom/0,0,16,8", the sides, their texture and, after slashes,
// c (hidden against a full block; c=U: the one above), t (tinted; t1: by the second tint), a rotation or a UV rectangle (else from the position).
inline std::string box(Vec a, Vec b, std::string_view faces, Tilt tilt = {}, bool shade = true) {
    std::string out;
    while (!faces.empty()) {
        std::string_view const face = faces.substr(0, faces.find(' '));
        faces.remove_prefix(std::min(faces.size(), face.size() + 1));
        size_t const           hash = face.find('#');
        std::string_view const dirs = face.substr(0, hash);
        std::string_view       rest = face.substr(hash);
        std::string            body;
        char                   cull = 0; // the block that hides it; 1: the one it faces
        for (bool first = true; !rest.empty(); first = false) {
            std::string_view const part = rest.substr(0, rest.find('/'));
            rest.remove_prefix(std::min(rest.size(), part.size() + 1));
            if (first) body = std::format(R"("texture":"{}")", part);
            else if (part[0] == 'c') cull = part.size() > 2 ? part[2] : 1;
            else if (part[0] == 't') body += std::format(R"(,"tintindex":{})", part.size() > 1 ? part.substr(1) : "0");
            else if (part[0] == 'r') body += std::format(R"(,"rotation":{})", part.substr(1));
            else body += std::format(R"(,"uv":[{}])", part);
        }
        for (char d : dirs)
            out += std::format(R"({}"{}":{{{}{}}})", out.empty() ? "" : ",", dirName(d), body,
                               cull ? std::format(R"(,"cullface":"{}")", dirName(cull == 1 ? d : cull)) : std::string{});
    }
    std::string turn;
    if (tilt.axis)
        turn = std::format(R"("rotation":{{"origin":[{},{},{}],"axis":"{}","angle":{}{}}},)", tilt.origin[0], tilt.origin[1],
                           tilt.origin[2], tilt.axis, tilt.angle, tilt.rescale ? R"(,"rescale":true)" : "");
    return std::format(R"({{"from":[{},{},{}],"to":[{},{},{}],{}{}"faces":{{{}}}}})", a[0], a[1], a[2], b[0], b[1], b[2], turn,
                       shade ? "" : R"("shade":false,)", out);
}

using Boxes = std::vector<std::string>;
using Models = std::map<std::string, std::string>;

// textures: "key=value ..."; no ao: lit evenly.
inline std::string shape(std::string_view textures, Boxes const& boxes, bool ao = true) {
    std::string t, e;
    while (!textures.empty()) {
        std::string_view const pair = textures.substr(0, textures.find(' '));
        textures.remove_prefix(std::min(textures.size(), pair.size() + 1));
        size_t const eq = pair.find('=');
        t += std::format(R"({}"{}":"{}")", t.empty() ? "" : ",", pair.substr(0, eq), pair.substr(eq + 1));
    }
    for (auto const& b : boxes) e += (e.empty() ? "" : ",") + b;
    return std::format(R"({{"parent":"block/block",{}"textures":{{{}}},"elements":[{}]}})", ao ? "" : R"("ambientocclusion":false,)", t, e);
}

inline std::string uv(double a, double b, double c, double d) { return std::format("{},{},{},{}", a, b, c, d); }

// Two planes through the middle, turned to the block's corners.
inline void diagonals(Boxes& out, double inset, double y0, double y1, std::string const& front, std::string const& back, bool shade) {
    Tilt const t{'y', 45, {8, 8, 8}, true};
    out.push_back(box({inset, y0, 8}, {16 - inset, y1, 8}, "N" + front + " S" + back, t, shade));
    out.push_back(box({8, y0, inset}, {8, y1, 16 - inset}, "W" + front + " E" + back, t, shade));
}

inline void pot(Boxes& out) {
    for (double x : {5.0, 10.0}) out.push_back(box({x, 0, 5}, {x + 1, 6, 11}, "D#flowerpot/c UNSWE#flowerpot"));
    for (double z : {5.0, 10.0}) out.push_back(box({6, 0, z}, {10, 6, z + 1}, "D#flowerpot/c UNS#flowerpot"));
    out.push_back(box({6, 0, 6}, {10, 4, 10}, "D#flowerpot/c/6,12,10,16 U#dirt"));
}

// Boxes written out: "x,y,z>x,y,z faces; ...", faces as box() takes them, then what goes for the box:
// "@x-45,8,1,8" (turned about an axis, how far, around which point; ",r": stretched to fit), "!" (not shaded).
inline void boxes(Boxes& out, std::string_view text) {
    auto next = [](std::string_view& from, char at) {
        std::string_view const part = from.substr(0, from.find(at));
        from.remove_prefix(std::min(from.size(), part.size() + 1));
        return part;
    };
    auto number = [&](std::string_view& from) { return std::strtod(std::string(next(from, ',')).c_str(), nullptr); };
    auto point  = [&](std::string_view& from) {
        Vec v;
        for (double& c : v) c = number(from);
        return v;
    };
    while (!text.empty()) {
        std::string_view one = next(text, ';');
        while (one.starts_with(' ')) one.remove_prefix(1);
        std::string_view to = next(one, ' '), from = next(to, '>');
        std::string      faces;
        Tilt             tilt;
        bool             shade = true;
        while (!one.empty()) {
            std::string_view word = next(one, ' ');
            if (word == "!") shade = false;
            else if (word.starts_with('@')) {
                tilt.axis = word[1];
                word.remove_prefix(2);
                tilt.angle   = number(word);
                tilt.origin  = point(word);
                tilt.rescale = word == "r";
            } else (faces += faces.empty() ? "" : " ") += word;
        }
        Vec const a = point(from), b = point(to);
        out.push_back(box(a, b, faces, tilt, shade));
    }
}
template <std::convertible_to<std::string_view> T> // (a braced list is Boxes)
std::string shape(std::string_view textures, T const& text, bool ao = true) {
    Boxes e;
    boxes(e, text);
    return shape(textures, e, ao);
}

} // namespace tessera::java::detail
