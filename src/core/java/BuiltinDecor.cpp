// Stand-ins for the vanilla Java shapes one block (or a few alike) has to itself: levers, bells,
// campfires, tripwire, eggs, petals... See BuiltinShapes.cpp for those others are built on.
#include "core/java/BuiltinBox.h"

namespace tessera::java::detail {
namespace {

using std::format;
using Text = std::string;

// Two planes, each turned its own way about the same point.
Text planes(std::string_view box, std::string_view faces, std::string_view around, std::string_view end) {
    return format("{0} {1} @y45,{2}{3}; {0} {1} @y-45,{2}{3}", box, faces, around, end);
}

// A cube whose walls also show from inside (each wall a thin box; the inside turned the other way round).
Text hollow(std::string_view side, std::string_view top) {
    return format("0,15.998,0>16,16,16 D{1}/c=U/0,16,16,0 U{1}/c; 0,0,0>16,0.002,16 D{1}/c U{1}/c=D/0,16,16,0; "
                  "0,0,0>16,16,0.002 N{0}/c S{0}/c=N/16,0,0,16; 0,0,15.998>16,16,16 N{0}/c=S/16,0,0,16 S{0}/c; "
                  "0,0,0>0.002,16,16 E{0}/c=W/16,0,0,16 W{0}/c; 15.998,0,0>16,16,16 E{0}/c W{0}/c=E/16,0,0,16",
                  side, top);
}

// A cage: a second cube turned inside out, for the far walls.
Text cage(std::string_view side, std::string_view top, std::string_view bottom) {
    Text far;
    for (std::string_view pair : {"NS", "EW", "SN", "WE"}) far += format("{}{}/c={}/16,0,0,16 ", pair[0], side, pair[1]);
    return format("0,0,0>16,16,16 NESW{0}/c U{1}/c D{2}/c; 15.998,0.002,0.002>0.002,15.998,15.998 {3}U{1}/c/16,0,0,16 D{2}/c/16,0,0,16", side,
                  top, bottom, far);
}

void cubes(Models& m) {
    m["block/crafter"] = shape("bottom=block/crafter_bottom top=block/crafter_top north=block/crafter_north south=block/crafter_south "
                               "west=block/crafter_west east=block/crafter_east particle=#north",
                               "0,0,0>16,16,16 D#bottom/c U#top/c/r180 N#north/c S#south/c W#west/c E#east/c");
    m["block/crafter_crafting_triggered"] = R"({"parent":"block/crafter_crafting"})";
    m["block/dried_kelp_block"] =
        shape("particle=block/dried_kelp_side down=block/dried_kelp_bottom up=block/dried_kelp_top north=block/dried_kelp_side "
              "east=block/dried_kelp_side south=block/dried_kelp_side west=block/dried_kelp_side",
              "0,0,0>16,16,16 D#down/c U#up/c N#north/c S#south/c/16,0,0,16 W#west/c E#east/c/16,0,0,16");
    m["block/chiseled_bookshelf_inventory"] =
        shape("top=block/chiseled_bookshelf_top side=block/chiseled_bookshelf_side front=block/chiseled_bookshelf_empty particle=#top",
              "0,0,0>16,16,16 N#front ESW#side UD#top");
    m["block/grass_block"] = shape("particle=block/dirt bottom=block/dirt top=block/grass_block_top side=block/grass_block_side "
                                   "overlay=block/grass_block_side_overlay",
                                   "0,0,0>16,16,16 D#bottom/c U#top/c/t NSWE#side/c; 0,0,0>16,16,16 NSWE#overlay/c/t");
    // Logs that keep their pictures upright whichever way they lie.
    Text const kUpright = "0,0,0>16,16,16 D#down/c U#up/c N#north/c S#south/c";
    m["block/cube_column_uv_locked_x"] = shape("particle=#side down=#side up=#side north=#side east=#end south=#side west=#end",
                                               "0,0,0>16,16,16 DUNS#side/c/r90 WE#end/c");
    m["block/cube_column_uv_locked_y"] =
        shape("particle=#side down=#end up=#end north=#side east=#side south=#side west=#side", kUpright + " W#west/c E#east/c");
    m["block/cube_column_uv_locked_z"] =
        shape("particle=#side down=#side up=#side north=#end east=#side south=#end west=#side", kUpright + " W#west/c/r90 E#east/c/r90");
    m["block/cube_all_inner_faces"]        = shape("particle=#all", cage("#all", "#all", "#all"));
    m["block/cube_bottom_top_inner_faces"] = shape("particle=#side", cage("#side", "#top", "#bottom"));

    m["block/powder_snow"]    = shape("texture=block/powder_snow particle=#texture", hollow("#texture", "#texture"));
    m["block/mangrove_roots"] = shape("side=block/mangrove_roots_side top=block/mangrove_roots_top particle=#side",
                                      "0,0,8>16,16,8 NS#side; 8,0,0>8,16,16 WE#side; " + hollow("#side", "#top"));
    m["block/slime_block"]    = shape("particle=block/slime_block texture=block/slime_block",
                                      "3,3,3>13,13,13 DUNSWE#texture; 0,0,0>16,16,16 DUNSWE#texture/c");
    m["block/honey_block"] = shape("particle=block/honey_block_top down=block/honey_block_bottom up=block/honey_block_top side=block/honey_block_side",
                                   "0,0,0>16,16,16 DUNSWE#down/c; 1,1,1>15,15,15 D#down U#up NSWE#side");
    m["block/beacon"]      = shape("particle=block/glass glass=block/glass obsidian=block/obsidian beacon=block/beacon",
                                   "0,0,0>16,16,16 DUNSWE#glass; 2,0.1,2>14,3,14 DU#obsidian NSWE#obsidian/2,13,14,16; 3,3,3>13,14,13 DUNSWE#beacon");

    // Not quite full ones.
    m["block/enchanting_table"] = shape("particle=block/enchanting_table_bottom bottom=block/enchanting_table_bottom "
                                        "top=block/enchanting_table_top side=block/enchanting_table_side",
                                        "0,0,0>16,12,16 D#bottom/c U#top NSWE#side/c");
    Text const kFrame = "particle=block/end_portal_frame_side bottom=block/end_stone top=block/end_portal_frame_top side=block/end_portal_frame_side";
    Text const frame  = "0,0,0>16,13,16 D#bottom/c U#top NSWE#side/c";
    m["block/end_portal_frame"]        = shape(kFrame, frame);
    m["block/end_portal_frame_filled"] = shape(kFrame + " eye=block/end_portal_frame_eye", frame + "; 4,13,4>12,16,12 U#eye/c NSWE#eye");
    m["block/stonecutter"] = shape("particle=block/stonecutter_bottom bottom=block/stonecutter_bottom top=block/stonecutter_top "
                                   "side=block/stonecutter_side saw=block/stonecutter_saw",
                                   "0,0,0>16,9,16 D#bottom/c U#top NSWE#side/c; 1,9,8>15,16,8 N#saw/1,9,15,16/t S#saw/15,9,1,16/t");
    m["block/heavy_core"]  = shape("all=block/heavy_core particle=block/heavy_core", "4,0,4>12,8,12 NESW#all/0,8,8,16 U#all/0,0,8,8 D#all/8,0,16,8");
    m["block/sniffer_egg"] = shape("particle=#north", "1,0,2>15,16,14 N#north/0,0,14,16 E#east/0,0,12,16 S#south/0,0,14,16 W#west/0,0,12,16 "
                                                      "U#top/c/0,0,14,12 D#bottom/c/0,0,14,12");
    m["block/dragon_egg"]  = shape("particle=block/dragon_egg all=block/dragon_egg",
                                   "6,15,6>10,16,10 NESW#all U#all/c; 5,14,5>11,15,11 NESWU#all; 4,13,4>12,14,12 NESWU#all; "
                                   "3,0,3>13,13,13 NESWU#all D#all/c; 2,1,2>14,11,14 NESWUD#all; 1,3,1>15,8,15 NESWUD#all");
    // A chorus plant as an item: an arm on every side.
    m["block/chorus_plant"] =
        shape("texture=block/chorus_plant inside=block/chorus_plant particle=block/chorus_plant",
              "2,14,2>14,16,14 U#texture/c NSWE#texture/c=U; 0,2,2>2,14,14 D#texture/c=W/16,14,14,2 UNS#texture/c=W W#texture/c; "
              "2,2,0>14,14,2 D#texture/c=N/14,2,2,0 UWE#texture/c=N N#texture/c; 2,2,14>14,14,16 D#texture/c=S/14,16,2,14 UWE#texture/c=S S#texture/c; "
              "14,2,2>16,14,14 D#texture/c=E/2,14,0,2 UNS#texture/c=E E#texture/c; 2,0,2>14,2,14 D#texture/c/14,14,2,2 NSWE#texture/c=D; "
              "2,2,2>14,14,14 D#inside/14,14,2,2 UNSWE#inside");
    // A chorus flower: a face on each side but its stem's.
    m["block/template_chorus_flower"] =
        shape("bottom=block/chorus_plant particle=#texture",
              "2,14,2>14,16,14 U#texture NSWE#bottom; 0,2,2>2,14,14 D#bottom/16,14,14,2 UNS#bottom W#texture; "
              "2,2,0>14,14,2 D#bottom/14,2,2,0 UWE#bottom N#texture; 2,2,14>14,14,16 D#bottom/14,16,2,14 UWE#bottom S#texture; "
              "14,2,2>16,14,14 D#bottom/2,14,0,2 UNS#bottom E#texture; 2,0,2>14,14,14 UNSWE#bottom D#bottom/14,14,2,2");
}

// Things lying against one wall or on the floor.
void sheets(Models& m) {
    auto wall = [&](Text const& name, Text const& textures, Text const& key, bool ao) {
        m["block/" + name] = shape(textures, format("0,0,0.1>16,16,0.1 N#{0}/16,0,0,16 S#{0}", key), ao);
    };
    wall("glow_lichen", "particle=block/glow_lichen glow_lichen=block/glow_lichen", "glow_lichen", false);
    wall("resin_clump", "particle=block/resin_clump texture=block/resin_clump", "texture", false);
    wall("sculk_vein", "particle=block/sculk_vein sculk_vein=block/sculk_vein", "sculk_vein", false);
    wall("mossy_carpet_side", "particle=#side", "side", true);

    m["block/frogspawn"] = shape("particle=block/frogspawn texture=block/frogspawn", "0,0.25,0>16,0.25,16 D#texture/0,16,16,0 U#texture", false);
    int n = 0;
    for (auto const& a : {std::array{0, 0, 8, 8}, std::array{0, 0, 8, 16}, std::array{8, 8, 16, 16}, std::array{0, 0, 16, 16}})
        m[format("block/template_leaf_litter_{}", ++n)] =
            shape("particle=#texture", format("{0},0.25,{1}>{2},0.25,{3} U#texture/t D#texture/{0},{3},{2},{1}/t", a[0], a[1], a[2], a[3]), false);
    m["block/nether_portal_ew"] = shape("particle=block/nether_portal portal=block/nether_portal", "6,0,0>10,16,16 EW#portal");
    m["block/nether_portal_ns"] = shape("particle=block/nether_portal portal=block/nether_portal", "0,0,6>16,16,10 NS#portal");

    // Petals: a quarter each, at its own height, on stems of two crossed planes.
    struct Stem {
        double      x, z; // the middle
        char const* around;
    };
    struct Quarter {
        int               x, z;
        double            y;
        std::vector<Stem> stems;
    };
    n = 0;
    for (auto const& q : {Quarter{0, 0, 2.99, {{4.25, -2.1, "0,0,0"}, {4.9, 2.8, "0,0,0"}, {9.15, 0.05, "0,0,0"}}}, Quarter{0, 8, 1, {{10.65, 5.25, "0,0,1"}}},
                          Quarter{8, 8, 2, {{18.15, 1.9, "0.5,0,0.5"}, {17.65, -2.85, "0,0,0"}, {13.4, 0, "0,0,0"}}}, Quarter{8, 0, 2, {{12.4, -7.2, "-1,0,-3"}}}}) {
        ++n;
        Text const petals = format("{0},{4},{1}>{2},{4},{3} U#flowerbed D#flowerbed/{0},{3},{2},{1}", q.x, q.z, q.x + 8, q.z + 8, q.y);
        Text       text   = n == 2 ? petals + "; " + petals : petals; // (that one is there twice, as in Java)
        int const  top    = 7 - int(q.y + 0.5);
        for (auto const& s : q.stems)
            text += format("; {0:g},0,{1:g}>{0:g},{2},{3:g} EW#stem/0,{4},1,7/t1 @y-45,{5}; {6:g},0,{7:g}>{8:g},{2},{7:g} NS#stem/0,{4},1,7/t1 @y-45,{5}", s.x,
                           s.z - 0.5, q.y, s.z + 0.5, top, s.around, s.x - 0.5, s.z, s.x + 0.5);
        m[format("block/flowerbed_{}", n)] = shape("particle=#flowerbed", text, false);
    }

    // Tripwire: half a pixel of string, in quarters; "attached" is another line of the picture.
    for (bool attached : {false, true})
        for (std::string_view arms : {"n", "ne", "ns", "nse", "nsew"}) {
            int const v = attached ? 2 : 0;
            Text      text;
            auto      along = [&](int from, bool x) {
                if (!text.empty()) text += "; ";
                text += x ? format("{},1.5,7.75>{},1.5,8.25 D#texture/0,{},16,{} U#texture/0,{},16,{} !", from, from + 4, v + 2, v, v, v + 2)
                          : format("7.75,1.5,{}>8.25,1.5,{} D#texture/16,{},0,{}/r90 U#texture/0,{},16,{}/r90 !", from, from + 4, v, v + 2, v, v + 2);
            };
            along(0, false), along(4, false);
            if (arms == "n") along(8, false);
            if (arms.find('s') != arms.npos) along(8, false), along(12, false);
            if (arms.find('w') != arms.npos) along(0, true), along(4, true);
            if (arms.find('e') != arms.npos) along(8, true), along(12, true);
            m[format("block/tripwire_{}{}", attached ? "attached_" : "", arms)] = shape("particle=block/tripwire texture=block/tripwire", text, false);
        }
    // Its hook: a ring (hollow, so with an inside) on a stick on a plate.
    struct Hook {
        char const *name, *ringTilt, *stickTilt;
        double      y, z; // the ring's near corner
        double      wire; // the string's height; 0: none
    };
    for (auto const& h : {Hook{"", " @x-45,8,6,5.2", " @x45,8,6,14", 3.8, 7.9, 0}, Hook{"_on", "", " @x-22.5,8,6,14", 4.2, 6.7, 0},
                          Hook{"_attached", " @x-22.5,8,4.2,6.7", "", 4.2, 6.7, 1.5}, Hook{"_attached_on", "", " @x-22.5,8,6,14", 3.4, 6.7, 0.5}}) {
        Text text;
        if (h.wire > 0) text = format("7.75,{0},0>8.25,{0},6.7 D#tripwire/16,6,0,8/r90 U#tripwire/0,6,16,8/r90 @x-22.5,8,0,0,r; ", h.wire);
        double const y1 = h.y + 0.8, z1 = h.z + 1.2, z2 = h.z + 2.4;
        text += format("6.2,{0:g},{2:g}>9.8,{1:g},{3:g} DU#hook/5,3,11,9 NE#hook/5,3,11,4 SW#hook/5,8,11,9{4}; ", h.y, y1, h.z, h.z + 3.6, h.ringTilt);
        text += format("7.4,{0:g},{3:g}>8.6,{1:g},{3:g} N#hook/7,8,9,9{4}; 7.4,{0:g},{2:g}>8.6,{1:g},{2:g} S#hook/7,3,9,4{4}; ", h.y, y1, z1, z2, h.ringTilt);
        text += format("7.4,{0:g},{2:g}>7.4,{1:g},{3:g} E#hook/7,8,9,9{4}; 8.6,{0:g},{2:g}>8.6,{1:g},{3:g} W#hook/7,3,9,4{4}; ", h.y, y1, z1, z2, h.ringTilt);
        text += format("7.4,5.2,10>8.8,6.8,14 D#wood/7,9,9,14 U#wood/7,2,9,7 {}#wood/7,9,9,11 W#wood/2,9,7,11 E#wood/9,9,14,11{}; ", *h.stickTilt ? "NS" : "N",
                       h.stickTilt);
        text += "6,1,14>10,9,16 D#wood/6,14,10,16 U#wood/6,0,10,2 N#wood S#wood/c W#wood/0,7,2,15 E#wood/14,7,16,15";
        m[format("block/tripwire_hook{}", h.name)] =
            shape(format("particle=block/oak_planks hook=block/tripwire_hook wood=block/oak_planks{}", h.wire > 0 ? " tripwire=block/tripwire" : ""), text);
    }
}

void plants(Models& m) {
    for (int age : {0, 1})
        for (int kind = 1; kind <= 4; ++kind) { // four stretches of cane side by side in the picture
            double const w = 2 + age, a = 8 - w / 2, b = 8 + w / 2, u = 3 * (kind - 1);
            m[format("block/bamboo{}_age{}", kind, age)] =
                shape("all=block/bamboo_stalk particle=block/bamboo_stalk",
                      Boxes{box({a, 0, a}, {b, 16, b}, format("D#all/c/{} U#all/c/{} NSWE#all/{}", uv(13, 4, 13 + w, 4 + w), uv(13, 0, 13 + w, w), uv(u, 0, u + w, 16)))});
        }
    for (auto const* size : {"large", "small"})
        m[format("block/bamboo_{}_leaves", size)] = shape(format("texture=block/bamboo_{0}_leaves particle=block/bamboo_{0}_leaves", size),
                                                          "0.8,0,8>15.2,16,8 NS#texture/0,0,16,16/t !; 8,0,0.8>8,16,15.2 WE#texture/0,0,16,16/t !", false);

    Text const kDrip = "top=block/big_dripleaf_top stem=block/big_dripleaf_stem side=block/big_dripleaf_side tip=block/big_dripleaf_tip "
                       "particle=block/big_dripleaf_top";
    auto dripStem = [](int height) { return planes(format("5,0,12>11,{},12", height), "NS#stem/3,0,14,16", "8,8,12", ",r !"); };
    m["block/big_dripleaf"] = shape(kDrip, "0,15,0>16,15,16 D#top/0,16,16,0 U#top !; 0,11,0>16,15,0.002 N#tip/c/0,0,16,4 S#tip/16,0,0,4 !; "
                                           "0,11,0>0.002,15,16 E#side/16,0,0,4 W#side/c/0,0,16,4 !; 15.998,11,0>16,15,16 E#side/c/16,0,0,4 W#side/0,0,16,4 !; "
                                               + dripStem(15));
    for (bool full : {false, true}) {
        Text const t = format(" @x{},8,15,16 !; ", full ? -45.0 : -22.5);
        m[full ? "block/big_dripleaf_full_tilt" : "block/big_dripleaf_partial_tilt"] =
            shape(kDrip, "0,15,0>16,15,16 D#top/16,16,0,0 U#top" + t + "0,11,0>16,15,0 NS#tip/0,0,16,4" + t + "0,11,0>0.002,15,16 E#side/16,0,0,4 W#side/c/0,0,16,4"
                             + t + "15.998,11,0>16,15,16 E#side/c/16,0,0,4 W#side/0,0,16,4" + t + dripStem(15));
    }
    m["block/big_dripleaf_stem"]     = shape("stem=block/big_dripleaf_stem particle=block/big_dripleaf_stem", dripStem(16));
    m["block/small_dripleaf_bottom"] = shape("stem=block/small_dripleaf_stem_bottom particle=block/big_dripleaf_stem",
                                             planes("4.5,0,8>11.5,16,8", "NS#stem/5,0,12,16", "8,8,8", " !"));
    m["block/small_dripleaf_top"] =
        shape("top=block/small_dripleaf_top side=block/small_dripleaf_side stem=block/small_dripleaf_stem_top particle=block/small_dripleaf_top",
              "8,3,8>15,3,15 D#top/8,0,0,8 U#top/8,8,0,0 !; 1,8.02,1>8,8.02,8 D#top/0,8,8,0 U#top/0,0,8,8 !; "
              "1,12.02,8>8,12.02,15 D#top/8,0,0,8/r270 U#top/0,0,8,8/r270 !; "
              "8,2,8>15,3,15 EWNS#side/0,0,8,1 !; 1,7.02,1>8,8.02,8 EWNS#side/0,0,8,1 !; 1,11.02,8>8,12.02,15 EWNS#side/0,0,8,1 !; "
                  + planes("4.5,0,8>11.5,14,8", "NS#stem/4,0,12,14", "8,8,8", " !"));
    m["item/big_dripleaf"]   = R"({"parent":"block/big_dripleaf"})";
    m["item/small_dripleaf"] = R"({"parent":"block/small_dripleaf_top"})";

    // Pitcher plants: the bulb in the ground, and what has grown of it.
    Text const kPitcher = "pitcher_top=block/pitcher_crop_top pitcher_side=block/pitcher_crop_side pitcher_bottom=block/pitcher_crop_bottom";
    Text const bulb     = "3,-1,3>13,5,13 NESW#pitcher_side/3,10,13,16 U#pitcher_top D#pitcher_bottom";
    auto const grown    = [&](int stage, Text const& key, Text const& leaves) {
        m[format("block/pitcher_crop_bottom_stage_{}", stage)] =
            shape(format("particle=block/pitcher_crop_top {}=block/pitcher_crop_bottom_stage_{} {}", key, stage, kPitcher), leaves + "; " + bulb, false);
    };
    m["block/pitcher_crop_bottom_stage_0"] =
        shape("particle=block/pitcher_crop_top " + kPitcher, "5,-1,5>11,3,11 NESW#pitcher_side/3,10,9,14 U#pitcher_top D#pitcher_bottom", false);
    grown(1, "stage_1", planes("0,5,8>16,21,8", "NS#stage_1/0,0,16,16", "8,5,8", " !"));
    grown(2, "stage_2", "0,5,8>16,21,8 NS#stage_2/0,0,16,16 @y45,8,6,8 !; 8,5,0>8,21,16 EW#stage_2/0,0,16,16 @y45,8,6,8 !");
    grown(3, "stage_3_bottom", planes("0,0,8>16,16,8", "NS#stage_3_bottom", "8,0,8", " !"));
    grown(4, "stage_4_bottom", "8,0,0>8,16,16 EW#stage_4_bottom @y45,8,0,8 !; 0,0,8>16,16,8 NS#stage_4_bottom @y45,8,0,8 !");
    for (int stage : {0, 1, 2}) // nothing above the bulb yet
        m[format("block/pitcher_crop_top_stage_{}", stage)] = R"({"textures":{"particle":"block/pitcher_crop_top"}})";
    m["block/pitcher_crop_top_stage_3"] = shape("particle=block/pitcher_crop_top stage_3_top=block/pitcher_crop_top_stage_3",
                                                planes("0,0,8>16,16,8", "NS#stage_3_top", "8,16,8", " !"), false);
    m["block/pitcher_crop_top_stage_4"] = shape("particle=block/pitcher_crop_top stage_4_top=block/pitcher_crop_top_stage_4",
                                                "8,0,0>8,16,16 EW#stage_4_top @y45,8,0,8 !; 0,0,8>16,16,8 NS#stage_4_top @y45,8,0,8 !", false);
    for (bool top : {false, true}) {
        char const* const part = top ? "top" : "bottom";
        m[format("block/pitcher_plant_{}", part)] =
            shape(format("particle=block/pitcher_crop_{0}_stage_4 {0}=block/pitcher_crop_{0}_stage_4", part),
                  format("8,-5,0>8,11,16 NS#{0}/0,0,0,16 EW#{0}/0,0,16,16 U#{0}/0,0,16,0/r90 D#{0}/0,0,16,0/r270 @y45,8,{1},8 !; "
                         "0,-5,8>16,11,8 NS#{0}/0,0,16,16 EW#{0}/0,0,0,16 UD#{0}/0,0,16,0 @y45,8,{1},8 !",
                         part, top ? 19 : 3),
                  false);
    }

    // The mangrove's seedling, standing and hanging.
    Text const propagule = "4.5,9,8>11.5,15,8 NS#sapling/4,1,11,7 @y45,8,0,8,r; 8,9,4.5>8,15,11.5 EW#sapling/4,1,11,7 @y45,8,0,8,r; "
                           "8,0,7>8,9,9 EW#sapling @y45,8,0,8,r; 7,0,8>9,9,8 NS#sapling @y45,8,0,8,r";
    m["block/mangrove_propagule"] = shape("particle=block/mangrove_propagule sapling=block/mangrove_propagule", propagule, false);
    for (int age = 0; age <= 4; ++age) {
        // Four leaves, the cap and its string; then the bud, and from age 2 the root under it.
        Text const edge = " NESW#propagule/0,0,2,0 ";
        Text       text = "7,13.611,10.0719>9,13.611,12.0719" + edge + "U#propagule/8,3,10,5/r180 D#propagule/6,3,8,5 @x22.5,8,16,8; "
                        + "10.0719,13.611,7>12.0719,13.611,9" + edge + "U#propagule/8,3,10,5/r90 D#propagule/6,3,8,5/r90 @z-22.5,8,16,8; "
                        + "7,13.611,3.92807>9,13.611,5.92807" + edge + "U#propagule/8,3,10,5 D#propagule/6,3,8,5/r180 @x-22.5,8,16,8; "
                        + "3.92807,13.611,7>5.92807,13.611,9" + edge + "U#propagule/8,3,10,5/r270 D#propagule/6,3,8,5/r270 @z22.5,8,16,8; "
                        + "7,13,7>9,14,9 NESW#propagule/0,2,2,3 U#propagule/0,0,2,2 D#propagule/0,3,2,5; "
                        + planes("7,14,8>9,16,8", "NS#propagule/0,0,2,2 EW#propagule/0,0,0,2 UD#propagule/0,0,2,0", "8,16,8", "");
        if (age > 0) text += format("; 7,10,7>9,13,9 NESW#propagule/0,7,2,10 U#propagule/0,5,2,7 D#propagule/{}", age == 1 ? "0,5,2,7" : "0,10,2,12");
        if (age > 1) {
            int const y = age == 2 ? 7 : age == 3 ? 3 : 0;
            text += format("; 7,{0},8>9,10,8 NS#propagule/3,{0},5,10 E#propagule/13,0,13,10 W#propagule/11,0,11,10 U#propagule/11,0,13,0 "
                           "D#propagule/11,10,13,10 @y45,8,16,8; 7,{0},8>9,10,8 NS#propagule/3,{0},5,10 E#propagule/11,0,11,10 "
                           "W#propagule/13,0,13,10 U#propagule/11,0,13,0/r180 D#propagule/11,10,13,10/r180 @y-45,8,16,8",
                           y);
        }
        m[format("block/mangrove_propagule_hanging_{}", age)] =
            shape("propagule=block/mangrove_propagule_hanging particle=block/mangrove_propagule_hanging", text);
    }

    // In pots.
    Text const kPot = "particle=block/flower_pot flowerpot=block/flower_pot dirt=block/dirt";
    Boxes      empty;
    pot(empty);
    auto potted = [&](char const* name, Text const& textures, Text const& text, bool ao) {
        Boxes e = empty;
        boxes(e, text);
        m[format("block/{}", name)] = shape(kPot + textures, e, ao);
    };
    potted("potted_bamboo", " bamboo=block/bamboo_stalk leaf=block/bamboo_singleleaf",
           "7,0,7>9,16,9 U#bamboo/c/13,0,15,2 NSWE#bamboo/6,0,8,16; 0,2,8>16,18,8 N#leaf/0,0,16,16 S#leaf/16,0,0,16 !", false);
    potted("potted_mangrove_propagule", " sapling=block/mangrove_propagule", propagule, false);
    potted("template_potted_azalea_bush", "",
           "4,15.9,4>12,16,12 D#top/4,12,12,4 U#top/c; 4,8,4>12,16,4 N#side/4,5,12,13 S#side/12,5,4,13; 4,8,12>12,16,12 N#side/12,5,4,13 S#side/4,5,12,13; "
           "4,8,4>4,16,12 W#side/4,5,12,13 E#side/12,5,4,13; 12,8,4>12,16,12 W#side/12,5,4,13 E#side/4,5,12,13; "
           "2.6,4,8>13.4,16,8 NS#plant/0,4,16,16 @y45,8,8,8,r; 8,4,2.6>8,16,13.4 WE#plant/0,4,16,16 @y45,8,8,8,r",
           true);
    m["block/potted_cactus"] = shape("particle=block/flower_pot flowerpot=block/flower_pot cactus_top=block/cactus_top cactus=block/cactus_side",
                                     "5,0,5>11,6,11 D#flowerpot/c/5,5,6,11 UNSWE#flowerpot; 6,5,6>10,16,10 U#cactus_top/c NSWE#cactus", false);

    // Plants with a glowing layer over them.
    Text const plain = "/0,0,16,16";
    Boxes      glow, potGlow = empty;
    for (Text const t : {"#cross", "#cross_emissive"}) diagonals(glow, 0.8, 0, 16, t + plain, t + plain, false);
    for (Text const t : {"#plant", "#cross_emissive"}) diagonals(potGlow, 2.6, 4, 16, t + plain, t + plain, false);
    m["block/cross_emissive"]            = shape("particle=#cross", glow, false);
    m["block/flower_pot_cross_emissive"] = shape(kPot, potGlow, false);

    m["block/template_azalea"] =
        shape("particle=block/azalea_plant plant=block/azalea_plant",
              "0,16,0>16,16,16 D#top/0,16,16,0 U#top/c; 0,5,0>16,16,0.01 N#side/c S#side/16,0,0,11; 0,5,15.99>16,16,16 N#side/16,0,0,11 S#side/c; "
              "0,5,0>0.01,16,16 W#side/c E#side/16,0,0,11; 15.99,5,0>16,16,16 W#side/16,0,0,11 E#side/c; "
              "0.1,0,8>15.9,15.9,8 NS#plant/0,0,16,16 @y45,8,8,8,r; 8,0,0.1>8,15.9,15.9 WE#plant/0,0,16,16 @y45,8,8,8,r");
    m["block/sunflower_top"] = shape("particle=block/sunflower_front cross=block/sunflower_top back=block/sunflower_back front=block/sunflower_front",
                                     "0.8,0,8>15.2,8,8 NS#cross/0,8,16,16 @y45,8,8,8,r !; 8,0,0.8>8,8,15.2 WE#cross/0,8,16,16 @y45,8,8,8,r !; "
                                     "9.6,-1,1>9.6,15,15 W#back/0,0,16,16 E#front/0,0,16,16 @z22.5,8,8,8,r !",
                                     false);
    m["block/spore_blossom"] =
        shape("particle=block/spore_blossom flower=block/spore_blossom base=block/spore_blossom_base",
              "1,15.9,1>15,15.9,15 UD#base !; 8,15.7,0>24,15.7,16 U#flower/0,0,16,16/r90 D#flower/0,16,16,0/r270 @z-22.5,8,16,0 !; "
              "-8,15.7,0>8,15.7,16 U#flower/0,0,16,16/r270 D#flower/0,16,16,0/r90 @z22.5,8,16,0 !; "
              "0,15.7,8>16,15.7,24 U#flower/16,16,0,0 D#flower/16,0,0,16 @x22.5,0,16,8 !; "
              "0,15.7,-8>16,15.7,8 U#flower/0,0,16,16 D#flower/0,16,16,0 @x-22.5,0,16,8 !");
    for (int stage : {0, 1, 2}) { // a cocoa pod grows out from its trunk; its stalk stays
        int const  y = 7 - 2 * stage, size = 4 + 2 * stage;
        Text const side = stage == 2 ? "8,4,16,13" : format("{},4,15,{}", 15 - size, 16 - y);
        m[format("block/cocoa_stage{}", stage)] =
            shape(format("particle=block/cocoa_stage{0} cocoa=block/cocoa_stage{0}", stage),
                  format("{},{},{}>{},12,15 DU#cocoa/0,0,{},{} NSE#cocoa/{} W#cocoa{}; 8,12,12>8,16,16 W#cocoa E#cocoa/16,0,12,4", 6 - stage, y, 11 - 2 * stage,
                         10 + stage, size, size, side, stage == 2 ? "/" + side : ""),
                  false);
    }
}

void clusters(Models& m) {
    // Sea pickles: a body with a lid just inside; the living ones have a sprout.
    struct Pickle {
        double x, z, height;
    };
    struct Group {
        char const*         count;
        std::vector<Pickle> pickles;
    };
    for (auto const& g : {Group{"", {{6, 6, 6}}}, Group{"two_", {{3, 3, 6}, {8, 8, 4}}}, Group{"three_", {{6, 9, 6}, {2, 2, 4}, {8, 4, 6}}},
                          Group{"four_", {{2, 2, 6}, {9, 10, 4}, {9, 2, 6}, {2, 8, 7}}}})
        for (bool alive : {true, false}) {
            Boxes e;
            for (auto const& [x, z, h] : g.pickles) {
                double const cx = x + 2, cz = z + 2;
                e.push_back(box({x, 0, z}, {x + 4, h, z + 4}, format("D#all/c/8,1,12,5 U#all/4,1,8,5 N#all/4,5,8,{0} S#all/0,5,4,{0} W#all/8,5,12,{0} E#all/12,5,16,{0}", 5 + h)));
                e.push_back(box({x, h - 0.05, z}, {x + 4, h - 0.05, z + 4}, "U#all/8,1,12,5"));
                if (!alive) continue;
                Tilt const t{'y', 45, {cx, 8, cz}, true};
                e.push_back(box({cx - 0.5, h - 0.8, cz}, {cx + 0.5, h + 2.7, cz}, "N#all/1,0,3,5 S#all/3,0,1,5", t, false));
                e.push_back(box({cx, h - 0.8, cz - 0.5}, {cx, h + 2.7, cz + 0.5}, "W#all/13,0,15,5 E#all/15,0,13,5", t, false));
            }
            m[format("block/{}{}sea_pickle{}", g.count, alive ? "" : "dead_", *g.count ? "s" : "")] = shape("particle=block/sea_pickle all=block/sea_pickle", e);
        }

    Boxes eggs;
    auto  egg = [&](char const* name, char const* textures, char const* text) { // one more beside the others
        boxes(eggs, text);
        m[format("block/{}", name)] = shape(textures, eggs);
    };
    egg("template_turtle_egg", "particle=#all", "5,0,4>9,7,8 D#all/c/0,0,4,4 U#all/0,0,4,4 NSWE#all/1,4,5,11");
    egg("template_two_turtle_eggs", "particle=#all", "1,0,7>5,5,11 D#all/c/6,7,10,11 U#all/6,7,10,11 NSWE#all/10,10,14,15");
    egg("template_three_turtle_eggs", "particle=#all", "11,0,7>14,4,10 D#all/c/5,0,8,3 U#all/5,0,8,3 NSWE#all/8,3,11,7");
    egg("template_four_turtle_eggs", "all=block/turtle_egg particle=#all", "6,0,9>10,4,13 DU#all/0,11,4,15 NSWE#all/4,11,8,15");

    // A dried ghast and its six curled legs.
    m["block/dried_ghast"] =
        shape("", "3,0,3>13,10,13 N#north/0,0,10,10 E#east/0,0,10,10 S#south/0,0,10,10 W#west/0,0,10,10 U#top/0,0,10,10/r180 D#bottom/c/10,0,0,10; "
                  "0,0,5>3,1,7 N#tentacles/1,1.5,2.5,2 E#tentacles/0,1.5,1,2 S#tentacles/3.5,1.5,5,2 W#tentacles/c/2.5,1.5,3.5,2 "
                  "U#tentacles/2.5,1.5,1.5,0/r90 D#tentacles/c/2.5,1.5,3.5,0/r90; "
                  "0,0,9>3,1,11 N#tentacles/1,3.5,2.5,4 E#tentacles/0,3.5,1,4 S#tentacles/3.5,3.5,5,4 W#tentacles/c/2.5,3.5,3.5,4 "
                  "U#tentacles/2.5,3.5,1.5,2/r90 D#tentacles/c/2.5,3.5,3.5,2/r90; "
                  "13,0,5>16,1,7 N#tentacles/2.5,7.5,1,8 E#tentacles/c/3.5,7.5,2.5,8 S#tentacles/5,7.5,3.5,8 W#tentacles/1,7.5,0,8 "
                  "U#tentacles/2.5,6,1.5,7.5/r90 D#tentacles/c/2.5,6,3.5,7.5/r90; "
                  "13,0,9>16,1,11 N#tentacles/2.5,5.5,1,6 E#tentacles/c/3.5,5.5,2.5,6 S#tentacles/5,5.5,3.5,6 W#tentacles/1,5.5,0,6 "
                  "U#tentacles/2.5,4,1.5,5.5/r90 D#tentacles/c/2.5,4,3.5,5.5/r90; "
                  "9,0,13>11,1,16 N#tentacles/6,2.5,5,3 E#tentacles/7.5,2.5,6,3 S#tentacles/c/8.5,2.5,7.5,3 W#tentacles/10,2.5,8.5,3 "
                  "U#tentacles/6,2.5,7.5,1.5/r90 D#tentacles/c/7.5,1.5,9,2.5/r270; "
                  "5,0,13>7,1,16 N#tentacles/6,1,5,1.5 E#tentacles/7.5,1,6,1.5 S#tentacles/c/8.5,1,7.5,1.5 W#tentacles/10,1,8.5,1.5 "
                  "U#tentacles/6,1,7.5,0/r90 D#tentacles/c/7.5,0,9,1/r270");
}

void devices(Models& m) {
    for (bool on : {false, true})
        m[on ? "block/lever_on" : "block/lever"] = shape("particle=block/cobblestone base=block/cobblestone lever=block/lever",
                                                         format("5,-0.02,4>11,2.98,12 D#base/c U#base NS#base/5,0,11,3 WE#base/4,0,12,3; "
                                                                "7,1,7>9,11,9 U#lever/7,6,9,8 NSWE#lever/7,6,9,16 @x{},8,1,8",
                                                                on ? 45 : -45),
                                                         false);
    Text const kBell = "particle=block/bell_bottom bar=block/dark_oak_planks";
    Text const post  = "NS#post/0,1,2,16 EW#post/0,1,4,16 UD#post/c/0,0,2,4";
    m["block/bell_between_walls"] = shape(kBell, "0,13,7>16,15,9 N#bar/2,2,14,4 EW#bar/c/5,4,7,6 SUD#bar/2,3,14,5");
    m["block/bell_wall"]          = shape(kBell, "3,13,7>16,15,9 N#bar/2,2,14,4 E#bar/c/5,4,7,6 SUD#bar/2,3,14,5 W#bar/5,4,7,6");
    m["block/bell_ceiling"]       = shape(kBell, "7,13,7>9,16,9 N#bar/7,2,9,5 E#bar/1,2,3,5 S#bar/6,2,8,5 W#bar/4,2,6,5 U#bar/c/1,3,3,5");
    m["block/bell_floor"] = shape(kBell + " post=block/stone", "2,13,7>14,15,9 N#bar/2,2,14,4 SUD#bar/2,3,14,5; 14,0,6>16,16,10 " + post + "; 0,0,6>2,16,10 " + post);
    m["block/grindstone"] =
        shape("pivot=block/grindstone_pivot round=block/grindstone_round side=block/grindstone_side particle=block/grindstone_side leg=block/dark_oak_log",
              "12,0,6>14,7,10 NSW#leg E#leg/10,16,6,9 D#leg/c; 2,0,6>4,7,10 NSW#leg E#leg/10,16,6,9 D#leg/c; "
              "12,7,5>14,13,11 NS#pivot/6,0,8,6 E#pivot/0,0,6,6 UD#pivot/8,0,10,6; 2,7,5>4,13,11 NS#pivot/6,0,8,6 W#pivot/0,0,6,6 UD#pivot/8,0,10,6; "
              "4,4,2>12,16,14 NSD#round/0,0,8,12 EW#side/0,0,12,12 U#round/c/0,0,8,12");
    m["block/lectern"] =
        shape("particle=block/lectern_sides bottom=block/oak_planks base=block/lectern_base front=block/lectern_front sides=block/lectern_sides top=block/lectern_top",
              "0,0,0>16,2,16 N#base/c ESW#base/c/0,6,16,8 U#base/r180 D#bottom/c; "
              "4,2,4>12,15,12 N#front/0,0,8,13 E#sides/2,16,15,8/r90 S#front/8,3,16,16 W#sides/2,8,15,16/r90; "
              "0.0125,12,3>15.9875,16,16 N#sides/0,0,16,4 EW#sides/0,4,13,8 S#sides/0,4,16,8 U#top/0,1,16,14/r180 D#bottom/0,0,16,13 @x-22.5,8,8,8");
    m["block/end_rod"] = shape("end_rod=block/end_rod particle=block/end_rod",
                               "6,0,6>10,1,10 D#end_rod/c/6,6,2,2 U#end_rod/2,2,6,6 NSWE#end_rod/2,6,6,7; 7,1,7>9,16,9 U#end_rod/c/2,0,4,2 NSWE#end_rod/0,0,2,15");

    m["block/brewing_stand"] = shape("particle=block/brewing_stand base=block/brewing_stand_base stand=block/brewing_stand",
                                     "7,0,7>9,14,9 DUNSWE#stand; 9,0,5>15,2,11 D#base/c USWE#base N#base/9,14,15,16; "
                                     "1,0,1>7,2,7 D#base/c/1,1,7,7 USW#base NE#base/1,14,7,16; 1,0,9>7,2,15 D#base/c/1,9,7,15 USW#base N#base/1,14,7,16 E#base/9,14,15,16");
    for (bool bottle : {true, false})
        for (int slot : {0, 1, 2}) { // an arm with a bottle is the picture's left half, one without its right
            Text const ahead = bottle ? "0,0,8,16" : "8,0,16,16", back = bottle ? "8,0,0,16" : "16,0,8,16";
            m[format("block/brewing_stand_{}{}", bottle ? "bottle" : "empty", slot)] =
                shape("particle=block/brewing_stand stand=block/brewing_stand",
                      slot == 0  ? format("8,0,8>16,16,8 N#stand/{} S#stand/{}", bottle ? ahead : back, bottle ? back : ahead)
                      : bottle ? format("-0.41,0,8>7.59,16,8 N#stand/{} S#stand/{} @y{},8,8,8", back, ahead, slot == 1 ? -45 : 45)
                               : format("-0.41,0,8>7.59,16,8 N#stand/{} S#stand/{} @y{},8,8,8", ahead, back, slot == 1 ? -45 : 45));
        }

    // Sculk sensors: a slab with four tendrils; the calibrated one has a crystal too.
    Text const tendrils = "-1,8,3>7,16,3 N#tendrils/4,8,12,16 S#tendrils/12,8,4,16 @y45,3,12,3; 9,8,3>17,16,3 N#tendrils/12,8,4,16 S#tendrils/4,8,12,16 @y-45,13,12,3; "
                          "9,8,13>17,16,13 N#tendrils/12,8,4,16 S#tendrils/4,8,12,16 @y45,13,12,13; -1,8,13>7,16,13 N#tendrils/4,8,12,16 S#tendrils/12,8,4,16 @y-45,3,12,13";
    Text const kSensor  = "bottom=block/sculk_sensor_bottom side=block/sculk_sensor_side tendrils=block/sculk_sensor_tendril_inactive particle=block/sculk_sensor_bottom";
    m["block/sculk_sensor"] = shape(kSensor + " top=block/sculk_sensor_top", "0,0,0>16,8,16 NESW#side/c U#top D#bottom/c; " + tendrils);
    m["block/calibrated_sculk_sensor"] =
        shape(kSensor + " top=block/calibrated_sculk_sensor_top amethyst=block/calibrated_sculk_sensor_amethyst calibrated_side=block/calibrated_sculk_sensor_input_side",
              "0,0,0>16,8,16 NEW#side/c S#calibrated_side/c U#top D#bottom/c; " + tendrils
                  + "; 8,8,0>8,20,16 EW#amethyst/0,4,16,16 @y45,8,9,8,r !; 0,8,8>16,20,8 NS#amethyst/0,4,16,16 @y45,8,9,8,r !");

    // A campfire's four logs around its embers; "lit_log" is what the fire shines on.
    for (bool lit : {false, true}) {
        Text const l     = lit ? "#lit_log" : "#log";
        Text const lying = " U#log/0,0,16,4/r90 D#log/c/0,0,16,4/r90; ", across = " U#log/0,0,16,4/r180 D" + l + (lit ? "/0,4,16,8; " : "/0,0,16,4; ");
        Text       text  = "1,0,0>5,4,16 NS#log/c/0,4,4,8 E" + l + "/0,1,16,5 W#log/16,0,0,4" + lying;
        text += "0,3,11>16,7,15 N" + l + "/16,0,0,4 EW#log/c/0,4,4,8 S" + l + "/0,0,16,4" + across;
        text += "11,0,0>15,4,16 NS#log/c/0,4,4,8 E#log/0,0,16,4 W" + l + "/16,1,0,5" + lying;
        text += "0,3,1>16,7,5 N" + l + "/0,0,16,4 EW#log/c/0,4,4,8 S" + l + "/16,0,0,4" + across;
        text += "5,0,0>11,1,16 N#log/c/0,15,6,16 S#log/c/10,15,16,16 U" + l + "/0,8,16,14/r90 D#log/c/0,8,16,14/r90";
        if (lit) text += "; 0.8,1,8>15.2,17,8 NS#fire/0,0,16,16 @y45,8,8,8,r !; 8,1,0.8>8,17,15.2 WE#fire/0,0,16,16 @y45,8,8,8,r !";
        m[lit ? "block/template_campfire" : "block/campfire_off"] = shape("particle=block/campfire_log log=block/campfire_log", text);
    }

    // Lit redstone torches: a halo of planes seen from inside.
    m["block/template_redstone_torch"] =
        shape("particle=#torch", "7,0,7>9,10,9 D#torch/c/7,13,9,15 U#torch/7,6,9,8 NESW#torch !; 6.5,7.5,6.5>9.5,7.5,9.5 U#torch/8,5,9,6 !; "
                                 "6.5,10.5,6.5>9.5,10.5,9.5 D#torch/7,5,8,6 !; 6.5,7.5,6.5>9.5,10.5,6.5 S#torch/9,6,10,7 !; 9.5,7.5,6.5>9.5,10.5,9.5 W#torch/6,7,7,8 !; "
                                 "6.5,7.5,9.5>9.5,10.5,9.5 N#torch/6,6,7,7 !; 6.5,7.5,6.5>6.5,10.5,9.5 E#torch/9,7,10,8 !",
              false);
    Text halo = "-1,3.5,7>1,13.5,9 D#torch/7,13,9,15 U#torch/7,6,9,8 NESW#torch/7,6,9,16 @z-22.5,0,3.5,8 !";
    for (std::string_view side : {"-1.5,8,6.5>1.5,11,9.5 U", "-1.5,14,6.5>1.5,17,9.5 D", "-1.5,11,3.5>1.5,14,6.5 S", "1.5,11,6.5>4.5,14,9.5 W",
                                  "-1.5,11,9.5>1.5,14,12.5 N", "-4.5,11,6.5>-1.5,14,9.5 E"})
        halo += format("; {}#torch/6,5,7,6 @z-22.5,0,3.5,8 !", side);
    m["block/template_redstone_torch_wall"] = shape("particle=#torch", halo, false);

    // Shelves: a back with a board above and below; what is between shows how it is joined.
    for (bool whole : {false, true}) { // as an item, with that filled in
        char const* const back = whole ? " S#all/c/0,0,8,1" : "";
        m[whole ? "block/template_shelf_inventory" : "block/template_shelf_body"] =
            shape("particle=#particle", format("0,0,13>16,16,16 {}E#all/c/8,0,9.5,8 S#all/c/8,0,16,8 W#all/c/14.5,0,16,8 D#all/c/16,6,8,4.5; "
                                               "0,0,11>16,4,13 N#all/0,6,8,8 E#all/c/1.5,6,2.5,8{} W#all/c/5.5,6,6.5,8 U#all/8,3.5,16,4.5 D#all/c/16,4.5,8,3.5; "
                                               "0,12,11>16,16,13 N#all/0,0,8,2 E#all/c/1.5,0,2.5,2{} W#all/c/5.5,0,6.5,2 U#all/c/16,6,8,5 D#all/8,5,16,6",
                                               whole ? "N#all/0,2,8,6 U#all/16,5,8,3.5 " : "U#all/c/16,5,8,3.5 ", back, back));
    }
    for (auto const& [name, part] : {std::pair{"center", "0,12,8,16"}, std::pair{"left", "0,8,8,12"}, std::pair{"right", "8,8,16,12"},
                                     std::pair{"unconnected", "8,12,16,16"}, std::pair{"unpowered", "0,2,8,6"}})
        m[format("block/template_shelf_{}", name)] = shape("particle=#particle", format("0,4,13>16,12,13 N#all/{}", part));

    // Bamboo's fence and gate, with pictures made for them (not cut from a plank).
    Text rails;
    for (int y : {12, 6})
        rails += format("; 7,{0},4>9,{1},12 EW#texture/8,0,16,3 U#texture/11,7,13,15 D#texture/11,15,13,7; 7,{0},-2>9,{1},0 N#texture/13,4,15,7 EW#texture/8,0,10,3 "
                        "UD#texture/{2}; 7,{0},16>9,{1},18 EW#texture/14,0,16,3 S#texture/13,4,15,7 UD#texture/11,13,13,15",
                        y, y + 3, y == 12 ? "11,7,13,9" : "11,13,13,15");
    m["block/custom_fence_inventory"] =
        shape("particle=#texture", "6,0,0>10,16,4 NES#texture/0,0,4,16 W#texture U#texture/4,0,8,4 D#texture/c/4,0,8,4; "
                                   "6,0,12>10,16,16 NSW#texture/0,0,4,16 E#texture U#texture/4,0,8,4 D#texture/c/4,0,8,4" + rails);
    for (bool low : {false, true})
        for (bool open : {false, true}) {
            int const d = low ? 3 : 0, a = 6 - d, b = 15 - d;
            Text      text = format("0,{0},7>2,{1},9 NES#texture/14,2,16,13 W#texture/c/14,2,16,13 U#texture/14,0,16,2 D#texture/16,13,14,15; "
                                    "14,{0},7>16,{1},9 NSW#texture/0,2,2,13 E#texture/c/0,2,2,13 U#texture/0,0,2,2 D#texture/2,13,0,15",
                                    5 - d, 16 - d);
            for (bool east : {false, true}) { // the two wings
                if (open) {
                    int const x = east ? 14 : 0, p = east ? 6 : 8, u = east ? 10 : 2; // where its post and rails lie in the picture
                    text += format("; {0},{1},13>{2},{3},15 NESW#texture/{4},3,{5},12 U#texture/{4},1,{5},3 D#texture/{4},14,{5},12", x, a, x + 2, b, p, p + 2);
                    for (int y : {a, a + 6}) {
                        bool const back = east && y != a; // that rail's picture is the other way round
                        text += format("; {0},{1},9>{2},{3},13 E#texture/{4},9,{5},12 W#texture/{6},3,{7},6 U#texture/{4},1,{5},3/r270 D#texture/{4},12,{5},14/r270", x, y,
                                       x + 2, y + 3, u, u + 4, back ? u + 4 : u, back ? u : u + 4);
                    }
                } else {
                    int const x = east ? 8 : 6, r = east ? 10 : 2, p = east ? 6 : 8, u = east ? 2 : 10;
                    text += format("; {0},{1},7>{2},{3},9 N{4}#texture/{5},3,{6},12 S#texture/{7},3,{8},12 U#texture/{5},1,{6},3 D#texture/{5},14,{6},12", x, a, x + 2, b,
                                   east ? 'E' : 'W', p, p + 2, 14 - p, 16 - p);
                    for (int y : {a, a + 6})
                        text += format("; {0},{1},7>{2},{3},9 N#texture/{4},3,{5},6 S#texture/{4},9,{5},12 U#texture/{4},1,{5},3 D#texture/{4},14,{5},12", r, y, r + 4, y + 3,
                                       u, u + 4);
                }
            }
            m[format("block/template_custom_fence_gate{}{}", low ? "_wall" : "", open ? "_open" : "")] = shape("particle=#particle", text);
        }

    m["item/spyglass_in_hand"] = shape("spyglass=item/spyglass_model particle=#spyglass",
                                       "7,8.5,7>9,13.5,9 NESW#spyglass/0,2,2,7 U#spyglass/0,0,2,2; "
                                       "6.9,2.4,6.9>9.1,8.6,9.1 NESW#spyglass/0,7,2,13 U#spyglass/0,5,2,7 D#spyglass/0,13,2,15");
    // Flat items others are made on (they differ in how they are held).
    // How items the game draws by code are shown: a pack's own model of one takes its view from these.
    auto view = [&](char const* name, char const* gui, char const* light = "side") {
        m[format("item/{}", name)] = format(R"({{"gui_light":"{}","display":{{"gui":{{{}}}}}}})", light, gui);
    };
    char const* const chest = R"("rotation":[30,45,0],"translation":[0,0,0],"scale":[0.625,0.625,0.625])";
    char const* const held  = R"("rotation":[15,-25,-5],"translation":[2,3,0],"scale":[0.65,0.65,0.65])";
    view("template_chest", chest);
    view("template_shulker_box", chest);
    view("template_bed", R"("rotation":[30,160,0],"translation":[2,3,0],"scale":[0.5325,0.5325,0.5325])");
    view("template_skull", R"("rotation":[30,45,0],"translation":[0,3,0],"scale":[1,1,1])");
    view("dragon_head", R"("rotation":[30,45,0],"translation":[-2,2,0],"scale":[0.6,0.6,0.6])");
    view("template_banner", R"("rotation":[30,20,0],"translation":[0,-3.25,0],"scale":[0.5325,0.5325,0.5325])", "front");
    view("decorated_pot", R"("rotation":[30,45,0],"translation":[0,0,0],"scale":[0.6,0.6,0.6])", "front");
    view("conduit", R"("rotation":[30,45,0],"translation":[0,0,0],"scale":[1,1,1])");
    view("template_copper_golem_statue", R"("rotation":[30,45,180],"translation":[0,2,0],"scale":[0.55,0.55,0.55])");
    for (char const* name : {"shield", "shield_blocking", "trident_in_hand", "trident_throwing"}) view(name, held, "front");
    for (auto const* name : {"template_music_disc", "spear_in_hand", "template_bundle_open_front", "template_bundle_open_back", "amethyst_bud"})
        m[format("item/{}", name)] = R"({"parent":"item/generated"})";
    // Shown their own way altogether, not as a block is.
    for (auto const* name : {"block/heavy_core", "item/spyglass_in_hand"}) m[name] = "{" + m[name].substr(m[name].find(',') + 1);
}

} // namespace

void addDecorStandIns(Models& m) { cubes(m), sheets(m), plants(m), clusters(m), devices(m); }

std::string decorStamp() { return __DATE__ " " __TIME__; }

} // namespace tessera::java::detail
