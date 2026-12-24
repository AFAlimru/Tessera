// Stand-ins for the vanilla Java shapes other models are built on (stairs, doors, fences, crops,
// panes...), so a pack that names them works without Java Edition. Written for Tessera from what
// the shapes are; the pictures are named only, and come from the player's own game.
// Which vanilla model puts which pictures on a shape is in BuiltinNames.inc.
#include "core/java/BuiltinBox.h"

namespace tessera::java::detail {
void        addDecorStandIns(Models& m); // BuiltinDecor.cpp
std::string decorStamp();
namespace {

// A candle with its wick; mirrored: the wick's back shows its picture the other way round.
void candle(Boxes& out, double x, double y, double z, double height, std::string const& t, bool mirrored) {
    out.push_back(box({x, y, z}, {x + 2, y + height, z + 2}, std::format("NSWE{0}/{1} U{0}/0,6,2,8 D{0}/c/0,14,2,16", t, uv(0, 8, 2, 8 + height))));
    for (double angle : {45.0, -45.0})
        out.push_back(box({x + 0.5, y + height, z + 1}, {x + 1.5, y + height + 1, z + 1},
                          std::format("N{0}/0,5,1,6 S{0}/{1}", t, mirrored ? "1,5,0,6" : "0,5,1,6"), {'y', angle, {x + 1, y + height, z + 1}}));
}

void doors(Models& m) {
    // A leaf on the west side. Its picture is turned about for the other hinge and when open, so the
    // handle stays on the far end; the edge on top and below follows.
    struct Leaf {
        char const *name, *north, *south, *west, *east, *up, *down;
    };
    static constexpr char const *kEdge = "0,0,3,16", *kEdgeBack = "3,0,0,16", *kFace = "0,0,16,16", *kBack = "16,0,0,16";
    for (auto const& l : {Leaf{"left", kEdgeBack, kEdge, kFace, kBack, "0,3,16,0/r90", "16,13,0,16/r90"},
                          Leaf{"left_open", kEdge, kEdge, kBack, kFace, "0,3,16,0/r270", "0,16,16,13/r90"},
                          Leaf{"right", kEdgeBack, kEdge, kBack, kFace, "0,0,16,3/r270", "0,13,16,16/r90"},
                          Leaf{"right_open", kEdgeBack, kEdgeBack, kFace, kBack, "0,0,16,3/r90", "16,16,0,13/r90"}})
        for (bool top : {false, true}) {
            std::string const t = top ? "#top" : "#bottom";
            m[std::format("block/door_{}_{}", top ? "top" : "bottom", l.name)] =
                shape("particle=" + t,
                      {box({0, 0, 0}, {3, 16, 16},
                           std::format("{0}{1}/c/{2} N{1}/c/{3} S{1}/c/{4} W{1}/c/{5} E{1}/{6}", top ? "U" : "D", t, top ? l.up : l.down,
                                       l.north, l.south, l.west, l.east))},
                      false);
        }
}

void trapdoors(Models& m) {
    // "orientable": the picture turns with the trapdoor, so its edges are taken the right way up.
    for (bool turns : {false, true}) {
        std::string const name = turns ? "block/template_orientable_trapdoor_" : "block/template_trapdoor_";
        char const* const edge = turns ? "NSWE#texture/c/0,0,16,3" : "NSWE#texture/c/0,16,16,13";
        char const* const top  = turns ? "U#texture/0,16,16,0" : "U#texture";
        char const* const open = turns ? "D#texture/c/0,0,16,3 U#texture/c/0,3,16,0 N#texture/0,16,16,0 S#texture/c/0,16,16,0 "
                                         "W#texture/c/0,0,16,3/r90 E#texture/c/0,3,16,0/r90"
                                       : "D#texture/c/0,13,16,16 U#texture/c/0,16,16,13 N#texture S#texture/c W#texture/c/16,0,13,16 "
                                         "E#texture/c/13,0,16,16";
        m[name + "bottom"] = shape("particle=#texture", {box({0, 0, 0}, {16, 3, 16}, std::format("D#texture/c {} {}", top, edge))});
        m[name + "top"]    = shape("particle=#texture", {box({0, 13, 0}, {16, 16, 16}, std::format("D#texture {}/c {}", top, edge))});
        m[name + "open"]   = shape("particle=#texture", {box({0, 0, 13}, {16, 16, 16}, open)});
    }
}

void fences(Models& m) {
    m["block/fence_post"] = shape("particle=#texture", {box({6, 0, 6}, {10, 16, 10}, "DU#texture/c NSWE#texture")});
    Boxes side, item{box({6, 0, 0}, {10, 16, 4}, "D#texture/c/6,0,10,4 UNSW#texture E#texture/0,0,4,16"),
                     box({6, 0, 12}, {10, 16, 16}, "D#texture/c/6,12,10,16 UNSW#texture E#texture/12,0,16,16")};
    for (double y : {12.0, 6.0}) {
        double const v = 13 - y; // the rail's top in the picture
        side.push_back(box({7, y, 0}, {9, y + 3, 9}, std::format("D#texture/7,0,9,9 U#texture N#texture/c W#texture E#texture/{}", uv(0, v, 9, v + 3))));
        item.push_back(box({7, y, 0}, {9, y + 3, 16}, "DUWE#texture"));
        std::string const near = uv(0, v, 2, v + 3), far = uv(14, v, 16, v + 3);
        item.push_back(box({7, y, -2}, {9, y + 3, 0},
                           std::format("D#texture/7,0,9,2 U#texture/7,14,9,16 N#texture W#texture/{} E#texture/{}", far, near)));
        item.push_back(box({7, y, 16}, {9, y + 3, 18},
                           std::format("D#texture/7,14,9,16 U#texture/7,0,9,2 S#texture W#texture/{} E#texture/{}", near, far)));
    }
    m["block/fence_side"]      = shape("particle=#texture", side);
    m["block/fence_inventory"] = shape("particle=#texture", item);

    // Fence gates: between walls all of it is 3 pixels lower, with the same part of the picture.
    for (bool wall : {false, true})
        for (bool open : {false, true}) {
            double const drop = wall ? 3 : 0;
            Boxes        e;
            auto         piece = [&](Vec a, Vec b, std::string_view sides, char culled = 0) {
                double const v0 = 16 - b[1], v1 = 16 - a[1];
                a[1] -= drop, b[1] -= drop;
                std::string faces = "U#texture D#texture/" + uv(a[0], a[2], b[0], b[2]);
                if (a[2] == 7) faces = "UD#texture";
                for (char d : sides) {
                    bool const front = d == 'N' || d == 'S';
                    double const u0 = front ? a[0] : a[2] > 8 ? 13 : 7;
                    faces += std::format(" {}#texture/{}{}", d, uv(u0, v0, front ? b[0] : u0 + 2, v1), d == culled ? "/c" : "");
                }
                e.push_back(box(a, b, faces));
            };
            piece({0, 5, 7}, {2, 16, 9}, "NSWE", 'W');
            piece({14, 5, 7}, {16, 16, 9}, "NSWE", 'E');
            for (double x : {0.0, 1.0}) // the two wings
                if (open) {
                    piece({14 * x, 6, 13}, {14 * x + 2, 15, 15}, "NSWE");
                    for (double y : {6.0, 12.0}) piece({14 * x, y, 9}, {14 * x + 2, y + 3, 13}, "WE");
                } else {
                    piece({6 + 2 * x, 6, 7}, {8 + 2 * x, 15, 9}, "NSWE");
                    for (double y : {6.0, 12.0}) piece({2 + 8 * x, y, 7}, {6 + 8 * x, y + 3, 9}, "NS");
                }
            m[std::format("block/template_fence_gate{}{}", wall ? "_wall" : "", open ? "_open" : "")] = shape("particle=#texture", e);
        }

    m["block/template_wall_post"]      = shape("particle=#wall", {box({4, 0, 4}, {12, 16, 12}, "DU#wall/c NSWE#wall")});
    m["block/template_wall_side"]      = shape("particle=#wall", {box({5, 0, 0}, {11, 14, 8}, "DN#wall/c UWE#wall")});
    m["block/template_wall_side_tall"] = shape("particle=#wall", {box({5, 0, 0}, {11, 16, 8}, "DUN#wall/c WE#wall")});
    m["block/wall_inventory"] =
        shape("particle=#wall", {box({4, 0, 4}, {12, 16, 12}, "D#wall/c UNSWE#wall"), box({5, 0, 0}, {11, 13, 16}, "DNS#wall/c UWE#wall")});

    char const* const kPane = "particle=#pane";
    m["block/template_glass_pane_post"] = shape(kPane, {box({7, 0, 7}, {9, 16, 9}, "DU#edge")}, false);
    m["block/template_glass_pane_side"] = shape(kPane, {box({7, 0, 0}, {9, 16, 7}, "D#edge/7,0,9,7 U#edge N#edge/c W#pane/16,0,9,16 E#pane")}, false);
    m["block/template_glass_pane_side_alt"] =
        shape(kPane, {box({7, 0, 9}, {9, 16, 16}, "D#edge U#edge/7,0,9,7 S#edge/c W#pane/7,0,0,16 E#pane")}, false);
    m["block/template_glass_pane_noside"]     = shape(kPane, {box({7, 0, 7}, {9, 16, 9}, "N#pane/9,0,7,16")}, false);
    m["block/template_glass_pane_noside_alt"] = shape(kPane, {box({7, 0, 7}, {9, 16, 9}, "E#pane")}, false);
}

void pistons(Models& m) {
    m["block/template_piston"] =
        shape("particle=#side", {box({0, 0, 0}, {16, 16, 16}, "D#side/c/r180 U#side/c N#platform/c S#bottom/c W#side/c/r270 E#side/c/r90")});
    m["block/piston_extended"] = shape("particle=#side", {box({0, 0, 4}, {16, 16, 16},
                                                              "D#side/c/0,4,16,16/r180 U#side/c/0,4,16,16 N#inside S#bottom/c "
                                                              "W#side/c/0,4,16,16/r270 E#side/c/0,4,16,16/r90")});
    for (bool brief : {false, true}) { // while moving, the arm is cut short at the block's end
        std::string const arm = brief ? "4,0,16,4" : "0,0,16,4";
        m[brief ? "block/template_piston_head_short" : "block/template_piston_head"] =
            shape("particle=#platform",
                  {box({0, 0, 0}, {16, 16, 4},
                       "D#side/c/0,0,16,4/r180 U#side/c/0,0,16,4 N#platform/c S#unsticky W#side/c/0,0,16,4/r270 E#side/c/0,0,16,4/r90"),
                   box({6, 6, 4}, {10, 10, brief ? 16.0 : 20.0},
                       std::format("D#side/{0}/r90 U#side/{0}/r270 W#side/{1} E#side/{0}", arm, brief ? "16,4,4,0" : "16,4,0,0"))});
    }
}

void plants(Models& m) {
    std::string const front = "#crop/0,0,16,16", back = "#crop/16,0,0,16";
    Boxes             crop, grass;
    for (double at : {4.0, 12.0}) {
        std::string const &a = at < 8 ? front : back, &b = at < 8 ? back : front;
        crop.push_back(box({at, -1, 0}, {at, 15, 16}, "W" + a + " E" + b, {}, false));
        crop.push_back(box({0, -1, at}, {16, 15, at}, "N" + a + " S" + b, {}, false));
        grass.push_back(box({0, 0, at}, {16, 16, at}, "NS#texture", {}, false));
        grass.push_back(box({at, 0, 0}, {at, 16, 16}, "WE#texture", {}, false));
    }
    m["block/crop"]              = shape("particle=#crop", crop, false);
    m["block/template_seagrass"] = shape("particle=#texture", grass);

    for (int age = 0; age <= 8; ++age) { // melon and pumpkin stems; 8: the bent one beside its fruit
        double const h = age == 8 ? 8 : 2 * (age + 1);
        Boxes        stem;
        diagonals(stem, 0, -1, h - 1, "#stem/t/" + uv(0, 0, 16, h), "#stem/t/" + uv(16, 0, 0, h), true);
        if (age == 8) stem.push_back(box({0, 0, 8}, {9, 16, 8}, "N#upperstem/t/9,0,0,16 S#upperstem/t"));
        m[age == 8 ? std::string("block/stem_fruit") : std::format("block/stem_growth{}", age)] = shape("particle=#stem", stem, false);
    }

    Boxes drip;
    diagonals(drip, 0.8, 0, 16, "#cross/0,0,16,16", "#cross/0,0,16,16", false);
    m["block/pointed_dripstone"] = shape("particle=#cross", drip);

    char const* const kPot = "particle=block/flower_pot flowerpot=block/flower_pot dirt=block/dirt";
    Boxes             empty;
    pot(empty);
    m["block/flower_pot"] = shape(kPot, empty, false);
    for (bool tinted : {false, true}) {
        Boxes             e = empty;
        std::string const t = std::string("#plant/0,0,16,16") + (tinted ? "/t" : "");
        diagonals(e, 2.6, 4, 16, t, t, false);
        m[tinted ? "block/tinted_flower_pot_cross" : "block/flower_pot_cross"] = shape(kPot, e, false);
    }

    m["block/coral_fan"] = shape("particle=#fan",
                                 {box({8, 0, 0}, {24, 0, 16}, "U#fan/0,0,16,16/r90 D#fan/0,16,16,0/r270", {'z', 22.5, {8, 0, 0}}, false),
                                  box({-8, 0, 0}, {8, 0, 16}, "U#fan/0,0,16,16/r270 D#fan/0,16,16,0/r90", {'z', -22.5, {8, 0, 0}}, false),
                                  box({0, 0, 8}, {16, 0, 24}, "U#fan/16,16,0,0 D#fan/16,0,0,16", {'x', -22.5, {0, 0, 8}}, false),
                                  box({0, 0, -8}, {16, 0, 8}, "U#fan/0,0,16,16 D#fan/0,16,16,0", {'x', 22.5, {0, 0, 8}}, false)},
                                 false);
    Boxes wallFan;
    for (double angle : {22.5, -22.5}) wallFan.push_back(box({0, 8, 0}, {16, 8, 16}, "U#fan D#fan/16,16,0,0", {'x', angle, {8, 8, 14}, true}, false));
    m["block/coral_wall_fan"] = shape("particle=#fan", wallFan, false);

    m["block/ladder"] =
        shape("particle=block/ladder texture=block/ladder", {box({0, 0, 15.2}, {16, 16, 15.2}, "N#texture S#texture/16,0,0,16", {}, false)}, false);
    m["block/vine"] = shape("particle=block/vine vine=block/vine", {box({0, 0, 0.8}, {16, 16, 0.8}, "N#vine/t/16,0,0,16 S#vine/t", {}, false)}, false);
    m["block/lily_pad"] =
        shape("particle=block/lily_pad texture=block/lily_pad", {box({0, 0.25, 0}, {16, 0.25, 16}, "D#texture/t/0,16,16,0 U#texture/t")}, false);
    m["block/cactus"] = shape("particle=block/cactus_side bottom=block/cactus_bottom top=block/cactus_top side=block/cactus_side",
                              {box({0, 0, 0}, {16, 16, 16}, "D#bottom/c U#top/c"), box({0, 0, 1}, {16, 16, 15}, "NS#side"),
                               box({1, 0, 0}, {15, 16, 16}, "WE#side")});
}

void lights(Models& m) {
    for (bool lit : {true, false}) { // an unlit one is shaded like any block
        std::string const end = lit ? "" : "_unlit";
        m["block/template_torch" + end] =
            shape("particle=#torch", {box({7, 0, 7}, {9, 10, 9}, "D#torch/c/7,13,9,15 U#torch/7,6,9,8 NSWE#torch", {}, !lit)}, false);
        m["block/template_torch_wall" + end] =
            shape("particle=#torch",
                  {box({-1, 3.5, 7}, {1, 13.5, 9}, "D#torch/7,13,9,15 U#torch/7,6,9,8 NSWE#torch/7,6,9,16", {'z', -22.5, {0, 3.5, 8}}, !lit)}, false);
    }
    Tilt const turn{'y', 45};
    m["block/template_lantern"] =
        shape("particle=#lantern", {box({5, 0, 5}, {11, 7, 11}, "D#lantern/c/0,9,6,15 U#lantern/0,9,6,15 NSWE#lantern/0,2,6,9"),
                                    box({6, 7, 6}, {10, 9, 10}, "U#lantern/1,10,5,14 NSWE#lantern/1,0,5,2"),
                                    box({6.5, 9, 8}, {9.5, 11, 8}, "N#lantern/14,1,11,3 S#lantern/11,1,14,3", turn, false),
                                    box({8, 9, 6.5}, {8, 11, 9.5}, "W#lantern/14,10,11,12 E#lantern/11,10,14,12", turn, false)});
    m["block/template_hanging_lantern"] =
        shape("particle=#lantern", {box({5, 1, 5}, {11, 8, 11}, "DU#lantern/0,9,6,15 NSWE#lantern/0,2,6,9"),
                                    box({6, 8, 6}, {10, 10, 10}, "DU#lantern/1,10,5,14 NSWE#lantern/1,0,5,2"),
                                    box({6.5, 11, 8}, {9.5, 15, 8}, "N#lantern/14,1,11,5 S#lantern/11,1,14,5", turn, false),
                                    box({8, 10, 6.5}, {8, 16, 9.5}, "W#lantern/14,6,11,12 E#lantern/11,6,14,12", turn, false)});
    m["block/template_chain"] = shape("particle=#texture all=#texture", {box({6.5, 0, 8}, {9.5, 16, 8}, "N#all/3,0,0,16 S#all/0,0,3,16", turn, false),
                                                                         box({8, 0, 6.5}, {8, 16, 9.5}, "W#all/6,0,3,16 E#all/3,0,6,16", turn, false)});

    struct Candle {
        double x, z, height;
    };
    struct Group {
        char const*         name;
        std::vector<Candle> candles; // the last is the tallest
    };
    for (auto const& g : {Group{"candle", {{7, 7, 6}}}, Group{"two_candles", {{5, 7, 5}, {9, 6, 6}}},
                          Group{"three_candles", {{7, 9, 3}, {5, 7, 5}, {8, 6, 6}}}, Group{"four_candles", {{6, 8, 3}, {9, 8, 5}, {5, 5, 5}, {8, 5, 6}}}}) {
        Boxes e;
        for (auto const& c : g.candles) candle(e, c.x, 0, c.z, c.height, "#all", c.height < 6);
        m[std::format("block/template_{}", g.name)] = shape("", e);
    }

    std::string const kCake = "particle=block/cake_side bottom=block/cake_bottom top=block/cake_top side=block/cake_side";
    Boxes             cake{box({1, 0, 1}, {15, 8, 15}, "D#bottom/c U#top NSWE#side")};
    m["block/cake"] = shape(kCake, cake);
    for (int eaten = 1; eaten <= 6; ++eaten)
        m[std::format("block/cake_slice{}", eaten)] =
            shape(kCake + " inside=block/cake_inner", {box({1.0 + 2 * eaten, 0, 1}, {15, 8, 15}, "D#bottom/c U#top NSE#side W#inside")});
    candle(cake, 7, 8, 7, 6, "#candle", false);
    m["block/template_cake_with_candle"] = shape(kCake, cake);
}

} // namespace

void addShapeStandIns(Models& m) {
    // Full cubes with a twist.
    Vec const o{0, 0, 0}, full{16, 16, 16};
    m["block/leaves"]           = shape("particle=#all", {box(o, full, "DUNSWE#all/c/t")});
    m["block/cube_directional"] = shape("", {box(o, full, "D#down/c/r180 U#up/c N#north/c S#south/c W#west/c/r270 E#east/c/r90")});
    m["block/cube_mirrored"]    = shape("", {box(o, full, "D#down/c/16,0,0,16 U#up/c/16,0,0,16 N#north/c/16,0,0,16 S#south/c/16,0,0,16 "
                                                          "W#west/c/16,0,0,16 E#east/c/16,0,0,16")});
    m["block/cube_mirrored_all"] = R"({"parent":"block/cube_mirrored","textures":{"particle":"#all","down":"#all","up":"#all","north":"#all",)"
                                   R"("south":"#all","west":"#all","east":"#all"}})";
    m["block/cube_north_west_mirrored"] = shape("", {box(o, full, "D#down/c U#up/c N#north/c/16,0,0,16 S#south/c W#west/c/16,0,0,16 E#east/c")});
    // Lying logs stand upright here too: the blockstate lays them down. Only the ring on top is turned about.
    m["block/cube_column_horizontal"]     = shape("particle=#side", {box(o, full, "D#end/c U#end/c/r180 NSWE#side/c")});
    m["block/template_glazed_terracotta"] = shape("particle=#pattern", {box(o, full, "DUW#pattern/c N#pattern/c/r90 S#pattern/c/r270 E#pattern/c/r180")});
    m["block/template_single_face"]       = shape("particle=#texture", {box(o, {16, 16, 0}, "N#texture/c")});

    // Slabs, stairs and other flat things.
    char const* const kSide = "particle=#side";
    std::string const half  = box(o, {16, 8, 16}, "D#bottom/c U#top NSWE#side/c");
    std::string const step  = box({8, 8, 0}, full, "U#top/c NSE#side/c W#side");
    m["block/slab"]         = shape(kSide, {half});
    m["block/slab_top"]     = shape(kSide, {box({0, 8, 0}, full, "D#bottom U#top/c NSWE#side/c")});
    m["block/stairs"]       = shape(kSide, {half, step});
    m["block/inner_stairs"] = shape(kSide, {half, step, box({0, 8, 8}, {8, 16, 16}, "U#top/c N#side SW#side/c")});
    m["block/outer_stairs"] = shape(kSide, {half, box({8, 8, 8}, full, "U#top/c SE#side/c NW#side")});
    m["block/carpet"]       = shape("particle=#wool", {box(o, {16, 1, 16}, "DNSWE#wool/c U#wool")});
    m["block/pressure_plate_up"]   = shape("particle=#texture", {box({1, 0, 1}, {15, 1, 15}, "D#texture/c UNSWE#texture")});
    m["block/pressure_plate_down"] = shape("particle=#texture", {box({1, 0, 1}, {15, 0.5, 15}, "D#texture/c U#texture NSWE#texture/1,15,15,15.5")});
    m["block/button_inventory"] =
        shape("particle=#texture", {box({5, 6, 6}, {11, 10, 10}, "D#texture U#texture/5,10,11,6 NS#texture/5,12,11,16 WE#texture/6,12,10,16")});
    m["block/template_farmland"]          = shape("particle=#dirt", {box(o, {16, 15, 16}, "DNSWE#dirt/c U#top")});
    m["block/template_daylight_detector"] = shape("particle=#top", {box(o, {16, 6, 16}, "DNSWE#side/c U#top")});
    m["block/dirt_path"] = shape("particle=block/dirt top=block/dirt_path_top side=block/dirt_path_side bottom=block/dirt",
                                 {box(o, {16, 15, 16}, "D#bottom/c U#top NSWE#side/c")});
    for (int h = 2; h <= 14; h += 2)
        m[std::format("block/snow_height{}", h)] =
            shape("particle=block/snow texture=block/snow", {box(o, {16, double(h), 16}, "DNSWE#texture/c U#texture")});

    // Rails, and redstone's arms (the glow and the line over it).
    for (auto const* kind : {"block/rail_flat", "block/rail_curved"})
        m[kind] = shape("particle=#rail", {box({0, 1, 0}, {16, 1, 16}, "D#rail/0,16,16,0 U#rail")}, false);
    for (bool ne : {true, false})
        m[ne ? "block/template_rail_raised_ne" : "block/template_rail_raised_sw"] =
            shape("particle=#rail", {box({0, 9, 0}, {16, 9, 16}, "D#rail/0,16,16,0 U#rail", {'x', ne ? 45.0 : -45.0, {8, 9, 8}, true})}, false);
    for (bool alt : {false, true}) {
        double const z = alt ? 8 : 0;
        Boxes        e;
        for (char const* t : {"#line/t", "#overlay"})
            e.push_back(box({0, 0.25, z}, {16, 0.25, z + 8}, std::format("U{0} D{0}/{1}", t, uv(0, z + 8, 16, z)), {}, false));
        m[alt ? "block/redstone_dust_side_alt" : "block/redstone_dust_side"] =
            shape("particle=block/redstone_dust_dot overlay=block/redstone_dust_overlay", e, false);
    }

    // A chiseled bookshelf: three sides, and a front of six slots.
    m["block/chiseled_bookshelf"] =
        shape("top=block/chiseled_bookshelf_top side=block/chiseled_bookshelf_side particle=#top", {box(o, full, "SWE#side/c DU#top/c")});
    struct Slot {
        char const* name;
        double      x0, x1;
    };
    for (auto const& s : {Slot{"left", 10, 16}, Slot{"mid", 5, 10}, Slot{"right", 0, 5}})
        for (bool top : {false, true})
            m[std::format("block/template_chiseled_bookshelf_slot_{}_{}", top ? "top" : "bottom", s.name)] =
                shape("particle=#texture", {box({s.x0, top ? 8.0 : 0.0, 0}, {s.x1, top ? 16.0 : 8.0, 0}, "N#texture/c")});

    // Item frames: a backing with a wooden rim, wider around a map.
    m["block/template_item_frame"] =
        shape("", {box({3, 3, 15.5}, {13, 13, 16}, "NS#back"), box({2, 2, 15}, {14, 3, 16}, "DUNSWE#wood"), box({2, 13, 15}, {14, 14, 16}, "DUNSWE#wood"),
                   box({2, 3, 15}, {3, 13, 16}, "NSWE#wood"), box({13, 3, 15}, {14, 13, 16}, "NSWE#wood")});
    Boxes map{box({1, 1, 15.001}, {15, 15, 16}, "NS#back")};
    for (double y : {0.0, 15.0})
        map.push_back(box({0, y, 15.001}, {16, y + 1, 16}, std::format("D#wood/0,0,16,1 U#wood/0,15,16,16 NS#wood W#wood/{} E#wood/{}",
                                                                       uv(15, 15 - y, 16, 16 - y), uv(0, 15 - y, 1, 16 - y))));
    for (double x : {0.0, 15.0}) map.push_back(box({x, 1, 15.001}, {x + 1, 15, 16}, "NS#wood W#wood/15,1,16,15 E#wood/0,1,1,15"));
    m["block/template_item_frame_map"] = shape("", map);

    // An anvil: foot, base, neck and head; its narrow sides show the picture lying down.
    m["block/template_anvil"] =
        shape("particle=block/anvil body=block/anvil", {box({2, 0, 2}, {14, 4, 14}, "D#body/c/r180 U#body/r180 NS#body W#body/0,2,4,14/r90 E#body/4,2,0,14/r270"),
                                                        box({4, 4, 3}, {12, 5, 13}, "U#body/r180 NS#body W#body/4,3,5,13/r90 E#body/5,3,4,13/r270"),
                                                        box({6, 5, 4}, {10, 10, 12}, "NS#body W#body/5,4,10,12/r90 E#body/10,4,5,12/r270"),
                                                        box({3, 10, 0}, {13, 16, 16}, "D#body/r180 U#top/r180 NS#body W#body/10,0,16,16/r90 E#body/16,0,10,16/r270")});
    m["block/template_lightning_rod"] = shape("particle=#texture", {box({6, 12, 6}, {10, 16, 10}, "DNSWE#texture/0,0,4,4 U#texture/4,4,0,0"),
                                                                    box({7, 0, 7}, {9, 12, 9}, "NSWE#texture/0,4,2,16 D#texture/0,4,2,6")});
    // A shrieker's bowl is hollow: its rim has an inside just off the outside.
    m["block/template_sculk_shrieker"] =
        shape("bottom=block/sculk_shrieker_bottom side=block/sculk_shrieker_side top=block/sculk_shrieker_top inner_top=block/sculk_shrieker_inner_top "
              "particle=block/sculk_shrieker_bottom",
              {box(o, {16, 8, 16}, "NSWE#side/c U#inner_top D#bottom/c"), box({1, 8, 1}, {15, 15, 15}, "NSWE#side U#top"),
               box({1, 14.98, 1}, {15, 14.98, 15}, "D#top"), box({1, 8, 14.98}, {15, 15, 14.98}, "N#side"), box({1, 8, 1.02}, {15, 15, 1.02}, "S#side"),
               box({14.98, 8, 1}, {14.98, 15, 15}, "W#side"), box({1.02, 8, 1}, {1.02, 15, 15}, "E#side")});
    // A vault is a cage: the second box is turned inside out, for its far walls.
    m["block/template_vault"] = shape("particle=#side", {box(o, full, "N#front/c SWE#side/c U#top/c D#bottom/c"),
                                                         box({15.998, 3.002, 0.002}, {0.002, 15.998, 15.998},
                                                             "N#front/16,0,0,13 SWE#side/16,0,0,13 U#top/16,0,0,16 D#bottom/0,0,16,16")});
    doors(m), trapdoors(m), fences(m), pistons(m), plants(m), lights(m);
    addDecorStandIns(m);
}

std::string shapesStamp() { return __DATE__ " " __TIME__ " " + decorStamp(); }

} // namespace tessera::java::detail
