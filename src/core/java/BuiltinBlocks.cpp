// Stand-ins for more vanilla Java models (redstone parts and other blocks packs commonly build on),
// so a pack works without the player's Java client. Written for Tessera from what the vanilla
// models do (shapes, which texture goes on which face), not copied from the game; the textures
// are named only, and come from the player's own game (Bedrock textures of the same picture).
#include <array>
#include <format>
#include <map>
#include <string>
#include <vector>

namespace tessera::java::detail {
namespace {

using Vec = std::array<double, 3>;

struct Face {
    char const*           dir;
    std::string           tex;
    std::array<double, 4> uv{-1, 0, 0, 0}; // uv[0] < 0: none (from the element's position)
    int                   rotation = 0;
    bool                  cull     = false;
    bool                  tint     = false;
};

std::string num(double v) { return std::format("{}", v); }

std::string element(Vec from, Vec to, std::vector<Face> const& faces) {
    std::string f;
    for (auto const& face : faces) {
        std::string body = std::format(R"("texture":"{}")", face.tex);
        if (face.uv[0] >= 0)
            body += std::format(R"(,"uv":[{},{},{},{}])", num(face.uv[0]), num(face.uv[1]), num(face.uv[2]), num(face.uv[3]));
        if (face.rotation) body += std::format(R"(,"rotation":{})", face.rotation);
        if (face.cull) body += std::format(R"(,"cullface":"{}")", face.dir);
        if (face.tint) body += R"(,"tintindex":0)";
        f += std::format(R"({}"{}":{{{}}})", f.empty() ? "" : ",", face.dir, body);
    }
    return std::format(R"({{"from":[{},{},{}],"to":[{},{},{}],"faces":{{{}}}}})", num(from[0]), num(from[1]), num(from[2]),
                       num(to[0]), num(to[1]), num(to[2]), f);
}

// textures: "key":"value" pairs, already JSON.
std::string model(std::string const& textures, std::vector<std::string> const& elements, bool ao = true) {
    std::string els;
    for (auto const& e : elements) els += (els.empty() ? "" : ",") + e;
    return std::format(R"({{{}"textures":{{{}}},"elements":[{}]}})", ao ? "" : R"("ambientocclusion":false,)", textures, els);
}

std::string tex(std::initializer_list<std::pair<char const*, std::string>> list) {
    std::string out;
    for (auto const& [k, v] : list) out += std::format(R"({}"{}":"{}")", out.empty() ? "" : ",", k, v);
    return out;
}

// The 2px slab of repeaters and comparators.
std::string slab() {
    std::array<double, 4> const edge{0, 14, 16, 16};
    return element({0, 0, 0}, {16, 2, 16},
                   {{"down", "#slab", {0, 0, 16, 16}, 0, true}, {"up", "#top", {0, 0, 16, 16}}, {"north", "#slab", edge, 0, true},
                    {"south", "#slab", edge, 0, true}, {"west", "#slab", edge, 0, true}, {"east", "#slab", edge, 0, true}});
}

// A redstone torch stub on the slab: 2x2 pixels, `height` tall, at (x, z).
std::string torch(double x, double z, double height, std::string const& t) {
    std::array<double, 4> const side{7, 6, 9, 6 + height};
    return element({x, 2, z}, {x + 2, 2 + height, z + 2},
                   {{"up", t, {7, 6, 9, 8}}, {"north", t, side}, {"south", t, side}, {"west", t, side}, {"east", t, side}});
}

// The glow of a lit torch: a 3-pixel shell around its tip, faces looking inwards.
void glow(std::vector<std::string>& out, double cx, double cy, double cz) {
    std::array<double, 4> const uv{6, 5, 7, 6};
    double const                x0 = cx - 1.5, x1 = cx + 1.5, y0 = cy - 1.5, y1 = cy + 1.5, z0 = cz - 1.5, z1 = cz + 1.5;
    out.push_back(element({x0, y0 - 3, z0}, {x1, y0, z1}, {{"up", "#lit", uv}}));
    out.push_back(element({x0, y1, z0}, {x1, y1 + 3, z1}, {{"down", "#lit", uv}}));
    out.push_back(element({x0, y0, z0 - 3}, {x1, y1, z0}, {{"south", "#lit", uv}}));
    out.push_back(element({x0, y0, z1}, {x1, y1, z1 + 3}, {{"north", "#lit", uv}}));
    out.push_back(element({x0 - 3, y0, z0}, {x0, y1, z1}, {{"east", "#lit", uv}}));
    out.push_back(element({x1, y0, z0}, {x1 + 3, y1, z1}, {{"west", "#lit", uv}}));
}

std::string box(Vec from, Vec to, std::string const& all, bool cull = false) {
    std::vector<Face> faces;
    for (auto const* d : {"down", "up", "north", "south", "west", "east"}) faces.push_back({d, all, {-1, 0, 0, 0}, 0, cull});
    return element(from, to, faces);
}

std::string cubeOf(std::string const& down, std::string const& up, std::string const& north, std::string const& south,
                   std::string const& west, std::string const& east, std::string const& particle) {
    return std::format(R"({{"parent":"block/cube","textures":{{{}}}}})",
                       tex({{"particle", particle}, {"down", down}, {"up", up}, {"north", north}, {"south", south}, {"west", west},
                            {"east", east}}));
}

} // namespace

std::string blocksStamp() { return __DATE__ " " __TIME__; }

void addBlockStandIns(std::map<std::string, std::string>& m) {
    // Comparators: the slab, two torches at the back, the front torch (lit while subtracting).
    for (bool on : {false, true})
        for (bool subtract : {false, true}) {
            std::string const top = on ? "block/comparator_on" : "block/comparator";
            std::vector<std::string> els{slab(), torch(4, 11, 5, on ? "#lit" : "#unlit"), torch(10, 11, 5, on ? "#lit" : "#unlit"),
                                         torch(7, 2, 3, subtract ? "#lit" : "#unlit")};
            if (on) glow(els, 5, 6, 12), glow(els, 11, 6, 12);
            if (subtract) glow(els, 8, 4, 3);
            m[std::format("block/comparator{}{}", on ? "_on" : "", subtract ? "_subtract" : "")] =
                model(tex({{"particle", top}, {"slab", "block/smooth_stone"}, {"top", top}, {"unlit", "block/redstone_torch_off"},
                           {"lit", "block/redstone_torch"}}),
                      els, false);
        }

    // Repeaters: a fixed torch at the front, the delay torch 2 pixels further back per tick; locked:
    // a bedrock bar in place of the delay torch.
    for (int delay = 1; delay <= 4; ++delay)
        for (bool on : {false, true})
            for (bool locked : {false, true}) {
                std::string const        top = on ? "block/repeater_on" : "block/repeater";
                std::string const        t   = on ? "#lit" : "#unlit";
                double const             z   = 4 + 2 * delay;
                std::vector<std::string> els{slab()};
                if (locked)
                    els.push_back(element({2, 2, z}, {14, 4, z + 2},
                                          {{"up", "#lock", {7, 2, 9, 14}, 90}, {"north", "#lock", {2, 7, 14, 9}},
                                           {"south", "#lock", {2, 7, 14, 9}}, {"west", "#lock", {6, 7, 8, 9}},
                                           {"east", "#lock", {6, 7, 8, 9}}}));
                else {
                    els.push_back(torch(7, z, 5, t));
                    if (on) glow(els, 8, 6, z + 1);
                }
                els.push_back(torch(7, 2, 5, t));
                if (on) glow(els, 8, 6, 3);
                m[std::format("block/repeater_{}tick{}{}", delay, on ? "_on" : "", locked ? "_locked" : "")] =
                    model(tex({{"particle", top}, {"slab", "block/smooth_stone"}, {"top", top}, {"lock", "block/bedrock"},
                               {"unlit", "block/redstone_torch_off"}, {"lit", "block/redstone_torch"}}),
                          els, false);
            }

    // Redstone dust: flat quads a quarter pixel up (the line tinted by power), the overlay above it.
    {
        std::string const t = tex({{"particle", "block/redstone_dust_dot"}, {"overlay", "block/redstone_dust_overlay"}});
        auto flat = [](double z0, double z1, char const* texture, bool tint) {
            return element({0, 0.25, z0}, {16, 0.25, z1},
                           {{"up", texture, {0, z0, 16, z1}, 0, false, tint}, {"down", texture, {0, z1, 16, z0}, 0, false, tint}});
        };
        m["block/redstone_dust_dot"] = model(t + R"(,"line":"block/redstone_dust_dot")",
                                             {flat(0, 16, "#line", true), flat(0, 16, "#overlay", false)}, false);
        for (int line : {0, 1}) {
            std::string const lt = std::format(R"(,"line":"block/redstone_dust_line{}")", line);
            m[std::format("block/redstone_dust_side{}", line)] = model(t + lt, {flat(0, 8, "#line", true), flat(0, 8, "#overlay", false)}, false);
            m[std::format("block/redstone_dust_side_alt{}", line)] =
                model(t + lt, {flat(8, 16, "#line", true), flat(8, 16, "#overlay", false)}, false);
        }
        auto wall = [](char const* texture, bool tint) {
            return element({0, 0, 0.25}, {16, 16, 0.25},
                           {{"south", texture, {0, 0, 16, 16}, 0, false, tint}, {"north", texture, {16, 0, 0, 16}, 0, false, tint}});
        };
        m["block/redstone_dust_up"] =
            model(t + R"(,"line":"block/redstone_dust_line0")", {wall("#line", true), wall("#overlay", false)}, false);
    }

    // Weighted pressure plates: 14x14 pixels, 1 pixel high (half a pixel while pressed).
    for (auto const& [name, texture] : {std::pair{"light_weighted_pressure_plate", "block/gold_block"},
                                        std::pair{"heavy_weighted_pressure_plate", "block/iron_block"}})
        for (bool down : {false, true}) {
            double const                h = down ? 0.5 : 1;
            std::array<double, 4> const edge{1, 15, 15, 15 + h};
            m[std::format("block/{}{}", name, down ? "_down" : "")] =
                model(tex({{"particle", texture}, {"texture", texture}}),
                      {element({1, 0, 1}, {15, h, 15},
                               {{"down", "#texture", {1, 1, 15, 15}, 0, true}, {"up", "#texture", {1, 1, 15, 15}},
                                {"north", "#texture", edge}, {"south", "#texture", edge}, {"west", "#texture", edge},
                                {"east", "#texture", edge}})});
        }

    // Daylight detectors: a 6-pixel slab.
    for (bool inverted : {false, true}) {
        std::string const           top = inverted ? "block/daylight_detector_inverted_top" : "block/daylight_detector_top";
        std::array<double, 4> const edge{0, 10, 16, 16};
        m[inverted ? "block/daylight_detector_inverted" : "block/daylight_detector"] =
            model(tex({{"particle", top}, {"top", top}, {"side", "block/daylight_detector_side"}}),
                  {element({0, 0, 0}, {16, 6, 16},
                           {{"down", "#side", {0, 0, 16, 16}, 0, true}, {"up", "#top", {0, 0, 16, 16}}, {"north", "#side", edge, 0, true},
                            {"south", "#side", edge, 0, true}, {"west", "#side", edge, 0, true}, {"east", "#side", edge, 0, true}})});
    }

    // Composter: a floor and four 2-pixel walls.
    {
        auto w = [](Vec a, Vec b, bool sides) {
            std::vector<Face> f{{"up", "#top"}, {"north", "#side"}, {"south", "#side"}};
            if (sides) f.push_back({"west", "#side"}), f.push_back({"east", "#side"});
            return element(a, b, f);
        };
        m["block/composter"] = model(tex({{"particle", "block/composter_side"}, {"top", "block/composter_top"},
                                          {"bottom", "block/composter_bottom"}, {"side", "block/composter_side"},
                                          {"inside", "block/composter_bottom"}}),
                                     {element({0, 0, 0}, {16, 2, 16}, {{"up", "#inside"}, {"down", "#bottom", {-1, 0, 0, 0}, 0, true}}),
                                      w({0, 0, 0}, {2, 16, 16}, true), w({14, 0, 0}, {16, 16, 16}, true),
                                      w({2, 0, 0}, {14, 16, 2}, false), w({2, 0, 14}, {14, 16, 16}, false)});
    }

    // Composter contents: the compost's top, 2 pixels higher per level.
    for (int level = 1; level <= 8; ++level) {
        bool const ready = level == 8;
        m[ready ? std::string("block/composter_contents_ready") : std::format("block/composter_contents{}", level)] =
            model(tex({{"particle", "block/composter_compost"}, {"inside", ready ? "block/composter_ready" : "block/composter_compost"}}),
                  {element({2, 0, 2}, {14, ready ? 15.0 : 1.0 + 2 * level, 14}, {{"up", "#inside"}})});
    }

    // Hopper: a rim and bowl, a narrower middle, and the spout (down, or sideways towards north).
    for (bool side : {false, true}) {
        auto rim = [](Vec a, Vec b, bool sides) {
            std::vector<Face> f{{"up", "#top", {-1, 0, 0, 0}, 0, true}, {"north", "#side", {-1, 0, 0, 0}, 0, true},
                                {"south", "#side", {-1, 0, 0, 0}, 0, true}};
            if (sides) f.push_back({"west", "#side", {-1, 0, 0, 0}, 0, true}), f.push_back({"east", "#side", {-1, 0, 0, 0}, 0, true});
            return element(a, b, f);
        };
        std::vector<std::string> els{
            element({0, 10, 0}, {16, 11, 16},
                    {{"down", "#inside"}, {"up", "#inside", {-1, 0, 0, 0}, 0, true}, {"north", "#side", {-1, 0, 0, 0}, 0, true},
                     {"south", "#side", {-1, 0, 0, 0}, 0, true}, {"west", "#side", {-1, 0, 0, 0}, 0, true},
                     {"east", "#side", {-1, 0, 0, 0}, 0, true}}),
            rim({0, 11, 0}, {2, 16, 16}, true), rim({14, 11, 0}, {16, 16, 16}, true), rim({2, 11, 0}, {14, 16, 2}, false),
            rim({2, 11, 14}, {14, 16, 16}, false),
            element({4, 4, 4}, {12, 10, 12}, {{"down", "#inside"}, {"north", "#side"}, {"south", "#side"}, {"west", "#side"}, {"east", "#side"}})};
        if (side)
            els.push_back(element({6, 4, 0}, {10, 8, 4},
                                  {{"down", "#inside"}, {"up", "#side"}, {"north", "#side", {-1, 0, 0, 0}, 0, true}, {"west", "#side"}, {"east", "#side"}}));
        else
            els.push_back(element({6, 0, 6}, {10, 4, 10},
                                  {{"down", "#inside", {-1, 0, 0, 0}, 0, true}, {"north", "#side"}, {"south", "#side"}, {"west", "#side"}, {"east", "#side"}}));
        m[side ? "block/hopper_side" : "block/hopper"] =
            model(tex({{"particle", "block/hopper_outside"}, {"top", "block/hopper_top"}, {"side", "block/hopper_outside"},
                       {"inside", "block/hopper_inside"}}),
                  els, false);
    }

    // Plain cubes.
    m["block/note_block"] = R"({"parent":"block/cube_all","textures":{"all":"block/note_block"}})";
    m["block/jukebox"]    = R"({"parent":"block/cube_top","textures":{"side":"block/jukebox_side","top":"block/jukebox_top"}})";
    m["block/target"]     = R"({"parent":"block/cube_column","textures":{"end":"block/target_top","side":"block/target_side"}})";
    for (auto const* kind : {"dispenser", "dropper"}) {
        m[std::format("block/{}", kind)] = std::format(
            R"({{"parent":"block/orientable","textures":{{"front":"block/{}_front","side":"block/furnace_side","top":"block/furnace_top"}}}})", kind);
        m[std::format("block/{}_vertical", kind)] = std::format(
            R"({{"parent":"block/orientable_vertical","textures":{{"front":"block/{}_front_vertical","side":"block/furnace_top"}}}})", kind);
    }
    for (int charge = 0; charge <= 4; ++charge)
        m[std::format("block/respawn_anchor_{}", charge)] =
            cubeOf("block/respawn_anchor_bottom", charge ? "block/respawn_anchor_top" : "block/respawn_anchor_top_off",
                   std::format("block/respawn_anchor_side{}", charge), std::format("block/respawn_anchor_side{}", charge),
                   std::format("block/respawn_anchor_side{}", charge), std::format("block/respawn_anchor_side{}", charge),
                   std::format("block/respawn_anchor_side{}", charge));

    // Observer: the face (north) and back (south); the top texture is turned on the up face.
    for (bool on : {false, true})
        m[on ? "block/observer_on" : "block/observer"] =
            model(tex({{"particle", "block/observer_front"}, {"front", "block/observer_front"}, {"side", "block/observer_side"},
                       {"top", "block/observer_top"}, {"bottom", on ? "block/observer_back_on" : "block/observer_back"}}),
                  {element({0, 0, 0}, {16, 16, 16},
                           {{"down", "#top", {0, 0, 16, 16}, 0, true}, {"up", "#top", {0, 16, 16, 0}, 0, true},
                            {"north", "#front", {0, 0, 16, 16}, 0, true}, {"south", "#bottom", {0, 0, 16, 16}, 0, true},
                            {"west", "#side", {0, 0, 16, 16}, 0, true}, {"east", "#side", {0, 0, 16, 16}, 0, true}})});

    // Pistons: the platform faces north; the side texture turned so its platform edge is at the front.
    {
        auto piston = [](std::string const& platform, double z0, std::string const& front) {
            std::array<double, 4> const s{0, z0, 16, 16};
            return model(tex({{"particle", "block/piston_side"}, {"side", "block/piston_side"}, {"bottom", "block/piston_bottom"},
                              {"platform", platform}, {"inside", "block/piston_inner"}}),
                         {element({0, 0, z0}, {16, 16, 16},
                                  {{"down", "#side", s, 180, true}, {"up", "#side", s, 0, true}, {"north", front, {0, 0, 16, 16}, 0, z0 == 0},
                                   {"south", "#bottom", {0, 0, 16, 16}, 0, true}, {"west", "#side", s, 270, true},
                                   {"east", "#side", s, 90, true}})});
        };
        m["block/piston"]        = piston("block/piston_top", 0, "#platform");
        m["block/sticky_piston"] = piston("block/piston_top_sticky", 0, "#platform");
        m["block/piston_base"]   = piston("block/piston_top", 4, "#inside");
    }

    // Scaffolding: four posts, the top frame and plate; unstable has a bottom frame too.
    for (bool unstable : {false, true}) {
        std::vector<std::string> els{element({0, 15.99, 0}, {16, 16, 16}, {{"up", "#top", {-1, 0, 0, 0}, 0, true}, {"down", "#top", {0, 16, 16, 0}}})};
        for (auto const& [x, z] : std::array<std::pair<double, double>, 4>{{{0, 0}, {0, 14}, {14, 14}, {14, 0}}})
            els.push_back(element({x, 0, z}, {x + 2, 16, z + 2},
                                  {{"north", "#side", {-1, 0, 0, 0}, 0, z == 0}, {"east", "#side", {-1, 0, 0, 0}, 0, x == 14},
                                   {"south", "#side", {-1, 0, 0, 0}, 0, z == 14}, {"west", "#side", {-1, 0, 0, 0}, 0, x == 0},
                                   {"down", "#bottom", {-1, 0, 0, 0}, 0, true}}));
        auto frame = [&](double y) {
            els.push_back(element({2, y, 0}, {14, y + 2, 2}, {{"north", "#side", {2, 0, 14, 2}, 0, true}, {"south", "#side", {2, 2, 14, 4}}, {"down", "#bottom"}}));
            els.push_back(element({2, y, 14}, {14, y + 2, 16}, {{"north", "#side", {14, 0, 2, 2}}, {"south", "#side", {2, 0, 14, 2}, 0, true}, {"down", "#bottom"}}));
            els.push_back(element({14, y, 2}, {16, y + 2, 14}, {{"east", "#side", {14, 0, 2, 2}, 0, true}, {"west", "#side", {14, 2, 2, 4}}, {"down", "#bottom"}}));
            els.push_back(element({0, y, 2}, {2, y + 2, 14}, {{"east", "#side", {2, 0, 14, 2}}, {"west", "#side", {14, 0, 2, 2}, 0, true}, {"down", "#bottom"}}));
        };
        frame(14);
        if (unstable) {
            els.push_back(element({0, 1.99, 0}, {16, 2, 16}, {{"up", "#top"}, {"down", "#top", {0, 16, 16, 0}}}));
            frame(0);
        }
        // (model() starts with "{": the parent goes in front of its fields)
        m[unstable ? "block/scaffolding_unstable" : "block/scaffolding_stable"] =
            "{\"parent\":\"block/block\"," + model(tex({{"particle", "block/scaffolding_top"}, {"top", "block/scaffolding_top"},
                                                        {"side", "block/scaffolding_side"}, {"bottom", "block/scaffolding_bottom"}}),
                                                   els)
                                                 .substr(1);
    }

    // Water cauldrons: the cauldron (walls on four legs) and the water at the level's height.
    for (auto const& [name, height] : {std::pair{"water_cauldron_level1", 9.0}, std::pair{"water_cauldron_level2", 12.0},
                                       std::pair{"water_cauldron_full", 15.0}}) {
        std::vector<std::string> els;
        auto                     wall = [&](Vec a, Vec b, std::vector<Face> f) {
            f.push_back({"up", "#top", {-1, 0, 0, 0}, 0, true});
            f.push_back({"down", "#inside"});
            els.push_back(element(a, b, f));
        };
        Face const n{"north", "#side", {-1, 0, 0, 0}, 0, true}, s{"south", "#side", {-1, 0, 0, 0}, 0, true},
            w{"west", "#side", {-1, 0, 0, 0}, 0, true}, e{"east", "#side", {-1, 0, 0, 0}, 0, true};
        Face const ni{"north", "#side"}, si{"south", "#side"}, wi{"west", "#side"}, ei{"east", "#side"};
        wall({0, 3, 0}, {2, 16, 16}, {n, ei, s, w});
        wall({14, 3, 0}, {16, 16, 16}, {n, e, s, wi});
        wall({2, 3, 0}, {14, 16, 2}, {n, si});
        wall({2, 3, 14}, {14, 16, 16}, {ni, s});
        els.push_back(element({2, 3, 2}, {14, 4, 14}, {{"up", "#inside"}, {"down", "#inside"}}));
        Face const down{"down", "#bottom", {-1, 0, 0, 0}, 0, true};
        els.push_back(element({0, 0, 0}, {4, 3, 2}, {n, ei, si, w, down}));
        els.push_back(element({0, 0, 2}, {2, 3, 4}, {ei, si, w, down}));
        els.push_back(element({12, 0, 0}, {16, 3, 2}, {n, e, si, wi, down}));
        els.push_back(element({14, 0, 2}, {16, 3, 4}, {e, si, wi, down}));
        els.push_back(element({0, 0, 14}, {4, 3, 16}, {ni, ei, s, w, down}));
        els.push_back(element({0, 0, 12}, {2, 3, 14}, {ni, ei, w, down}));
        els.push_back(element({12, 0, 14}, {16, 3, 16}, {ni, e, s, wi, down}));
        els.push_back(element({14, 0, 12}, {16, 3, 14}, {ni, e, wi, down}));
        els.push_back(element({2, 4, 2}, {14, height, 14}, {{"up", "#content", {-1, 0, 0, 0}, 0, false, true}}));
        m[std::string("block/") + name] =
            model(tex({{"particle", "block/cauldron_side"}, {"top", "block/cauldron_top"}, {"bottom", "block/cauldron_bottom"},
                       {"side", "block/cauldron_side"}, {"inside", "block/cauldron_inner"}, {"content", "block/water_still"}}),
                  els, false);
    }

    // Potions: the liquid (layer0, tinted by the item) under the bottle.
    for (auto const* kind : {"potion", "splash_potion", "lingering_potion"})
        m[std::format("item/{}", kind)] =
            std::format(R"({{"parent":"item/generated","textures":{{"layer0":"item/potion_overlay","layer1":"item/{}"}}}})", kind);
}

} // namespace tessera::java::detail
