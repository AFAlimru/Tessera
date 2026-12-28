// Java's block textures under the names Bedrock keeps the same pictures by, so a pack that names a
// vanilla Java texture draws with the player's own game (no Java Edition needed). Only names are here:
// the pairs were found by comparing the pictures of the two games pixel by pixel.
#include "core/java/JavaPack.h"

#include <array>
#include <map>
#include <string_view>

namespace tessera::java {

namespace {

std::map<std::string, std::string, std::less<>> const& renamedBlocks() {
    static std::map<std::string, std::string, std::less<>> const m = {
        {"acacia_leaves", "leaves_acacia"}, {"acacia_log_top", "log_acacia_top"}, {"activator_rail", "rail_activator"},
        {"activator_rail_on", "rail_activator_powered"}, {"allium", "flower_allium"}, {"andesite", "stone_andesite"},
        {"anvil", "anvil_base"}, {"anvil_top", "anvil_top_damaged_0"}, {"attached_melon_stem", "melon_stem_connected"},
        {"attached_pumpkin_stem", "pumpkin_stem_connected"}, {"azure_bluet", "flower_houstonia"},
        {"bamboo_large_leaves", "bamboo_leaf"}, {"bamboo_small_leaves", "bamboo_small_leaf"},
        {"big_dripleaf_side", "big_dripleaf_side1"}, {"big_dripleaf_tip", "big_dripleaf_side2"},
        {"birch_leaves", "leaves_birch"}, {"birch_log_top", "log_birch_top"},
        {"blast_furnace_front", "blast_furnace_front_off"}, {"blue_orchid", "flower_blue_orchid"},
        {"brain_coral", "coral_plant_pink"}, {"brain_coral_block", "coral_pink"}, {"brain_coral_fan", "coral_fan_pink"},
        {"bricks", "brick"}, {"brown_mushroom", "mushroom_brown"}, {"brown_mushroom_block", "mushroom_block_skin_brown"},
        {"bubble_coral", "coral_plant_purple"}, {"bubble_coral_block", "coral_purple"},
        {"bubble_coral_fan", "coral_fan_purple"}, {"campfire_fire", "campfire"}, {"carved_pumpkin", "pumpkin_face_off"},
        {"cave_vines", "cave_vines_head"}, {"cave_vines_lit", "cave_vines_head_berries"},
        {"cave_vines_plant", "cave_vines_body"}, {"cave_vines_plant_lit", "cave_vines_body_berries"},
        {"chipped_anvil_top", "anvil_top_damaged_1"}, {"chiseled_quartz_block", "quartz_block_chiseled"},
        {"chiseled_quartz_block_top", "quartz_block_chiseled_top"}, {"chiseled_red_sandstone", "red_sandstone_carved"},
        {"chiseled_sandstone", "sandstone_carved"}, {"chiseled_stone_bricks", "stonebrick_carved"},
        {"closed_eyeblossom", "eyeblossom_dormant"}, {"cobweb", "web"}, {"cornflower", "flower_cornflower"},
        {"cracked_stone_bricks", "stonebrick_cracked"}, {"creaking_heart", "creaking_heart_side_inactive"},
        {"creaking_heart_awake", "creaking_heart_side_active"}, {"creaking_heart_dormant", "creaking_heart_side_dormant"},
        {"creaking_heart_top", "creaking_heart_top_inactive"}, {"creaking_heart_top_awake", "creaking_heart_top_active"},
        {"crimson_nylium", "crimson_nylium_top"}, {"crimson_stem", "huge_fungus/crimson_log_side"},
        {"crimson_stem_top", "huge_fungus/crimson_log_top"}, {"crimson_trapdoor", "huge_fungus/crimson_trapdoor"},
        {"cut_red_sandstone", "red_sandstone_smooth"}, {"cut_sandstone", "sandstone_smooth"},
        {"damaged_anvil_top", "anvil_top_damaged_2"}, {"dandelion", "flower_dandelion"},
        {"dark_oak_leaves", "leaves_big_oak"}, {"dark_oak_log_top", "log_big_oak_top"},
        {"dark_prismarine", "prismarine_dark"}, {"dead_bush", "deadbush"}, {"detector_rail", "rail_detector"},
        {"detector_rail_on", "rail_detector_powered"}, {"diorite", "stone_diorite"}, {"dirt_path_side", "grass_path_side"},
        {"dirt_path_top", "grass_path_top"}, {"dried_kelp_bottom", "dried_kelp_top"},
        {"dried_kelp_side", "dried_kelp_side_a"}, {"end_portal_frame_eye", "endframe_eye"},
        {"end_portal_frame_side", "endframe_side"}, {"end_portal_frame_top", "endframe_top"},
        {"end_stone_bricks", "end_bricks"}, {"farmland", "farmland_dry"}, {"farmland_moist", "farmland_wet"},
        {"fire_coral", "coral_plant_red"}, {"fire_coral_block", "coral_red"}, {"fire_coral_fan", "coral_fan_red"},
        {"firefly_bush_emissive", "firefly_bush_firefly"}, {"fletching_table_front", "fletcher_table_side2"},
        {"fletching_table_side", "fletcher_table_side1"}, {"fletching_table_top", "fletcher_table_top"},
        {"flowering_azalea_leaves", "azalea_leaves_flowers"}, {"furnace_front", "furnace_front_off"},
        {"granite", "stone_granite"}, {"grass_block_side", "grass_side_carried"}, {"grass_block_side_overlay", "grass_side"},
        {"grass_block_top", "grass_top"}, {"honey_block_bottom", "honey_bottom"}, {"honey_block_side", "honey_side"},
        {"honey_block_top", "honey_top"}, {"honeycomb_block", "honeycomb"}, {"horn_coral", "coral_plant_yellow"},
        {"horn_coral_block", "coral_yellow"}, {"horn_coral_fan", "coral_fan_yellow"}, {"item_frame", "itemframe_background"},
        {"jack_o_lantern", "pumpkin_face_on"}, {"jigsaw_bottom", "jigsaw_back"}, {"jigsaw_top", "jigsaw_front"},
        {"jungle_leaves", "leaves_jungle"}, {"jungle_log_top", "log_jungle_top"}, {"kelp", "kelp_top"},
        {"kelp_plant", "kelp_a"}, {"large_fern_bottom", "double_plant_fern_bottom"},
        {"large_fern_top", "double_plant_fern_top"}, {"lilac_bottom", "double_plant_syringa_bottom"},
        {"lilac_top", "double_plant_syringa_top"}, {"lily_of_the_valley", "flower_lily_of_the_valley"},
        {"lily_pad", "waterlily"}, {"melon_stem", "melon_stem_disconnected"}, {"mossy_cobblestone", "cobblestone_mossy"},
        {"mossy_stone_bricks", "stonebrick_mossy"}, {"mushroom_stem", "mushroom_block_skin_stem"},
        {"nether_bricks", "nether_brick"}, {"nether_portal", "portal"}, {"nether_quartz_ore", "quartz_ore"},
        {"oak_leaves", "leaves_oak"}, {"oak_log_top", "log_oak_top"}, {"oak_trapdoor", "trapdoor"},
        {"open_eyeblossom", "eyeblossom_stem_blooming"}, {"open_eyeblossom_emissive", "eyeblossom_eyes_blooming"},
        {"orange_tulip", "flower_tulip_orange"}, {"oxeye_daisy", "flower_oxeye_daisy"}, {"packed_ice", "ice_packed"},
        {"pale_hanging_moss", "pale_hanging_moss_middle"}, {"pale_moss_carpet", "pale_moss"},
        {"pale_moss_carpet_side_small", "pale_moss_carpet_side_tip"},
        {"pale_moss_carpet_side_tall", "pale_moss_carpet_side_base"}, {"peony_bottom", "double_plant_paeonia_bottom"},
        {"peony_top", "double_plant_paeonia_top"}, {"pink_tulip", "flower_tulip_pink"}, {"podzol_side", "dirt_podzol_side"},
        {"podzol_top", "dirt_podzol_top"}, {"pointed_dripstone_down_tip_merge", "pointed_dripstone_down_merge"},
        {"pointed_dripstone_up_tip_merge", "pointed_dripstone_up_merge"}, {"polished_andesite", "stone_andesite_smooth"},
        {"polished_diorite", "stone_diorite_smooth"}, {"polished_granite", "stone_granite_smooth"}, {"poppy", "flower_rose"},
        {"powered_rail", "rail_golden"}, {"powered_rail_on", "rail_golden_powered"}, {"prismarine", "prismarine_rough"},
        {"pumpkin_stem", "pumpkin_stem_disconnected"}, {"quartz_pillar", "quartz_block_lines"},
        {"quartz_pillar_top", "quartz_block_lines_top"}, {"rail", "rail_normal"}, {"rail_corner", "rail_normal_turned"},
        {"red_mushroom", "mushroom_red"}, {"red_mushroom_block", "mushroom_block_skin_red"},
        {"red_nether_bricks", "red_nether_brick"}, {"red_sandstone", "red_sandstone_normal"},
        {"red_tulip", "flower_tulip_red"}, {"rooted_dirt", "dirt_with_roots"},
        {"rose_bush_bottom", "double_plant_rose_bottom"}, {"rose_bush_top", "double_plant_rose_top"},
        {"sandstone", "sandstone_normal"}, {"short_grass", "tallgrass"}, {"shulker_box", "shulker_top_undyed"},
        {"slime_block", "slime"}, {"smoker_front", "smoker_front_off"}, {"soul_campfire_fire", "soul_campfire"},
        {"spawner", "mob_spawner"}, {"spruce_leaves", "leaves_spruce"}, {"spruce_log_top", "log_spruce_top"},
        {"stone_bricks", "stonebrick"},
        // Bedrock's stonecutter_* are its old look; Java's pictures are the 2s.
        {"stonecutter_bottom", "stonecutter2_bottom"}, {"stonecutter_saw", "stonecutter2_saw"},
        {"stonecutter_side", "stonecutter2_side"}, {"stonecutter_top", "stonecutter2_top"},
        // Java tints its water, Bedrock's water_still is blue already: the grey ones are Java's.
        {"water_flow", "water_flow_grey"}, {"water_still", "water_still_grey"},
        {"stripped_cherry_log", "stripped_cherry_log_side"},
        {"stripped_crimson_stem", "huge_fungus/stripped_crimson_stem_side"},
        {"stripped_crimson_stem_top", "huge_fungus/stripped_crimson_stem_top"},
        {"stripped_mangrove_log", "stripped_mangrove_log_side"}, {"stripped_pale_oak_log", "stripped_pale_oak_log_side"},
        {"stripped_warped_stem", "huge_fungus/stripped_warped_stem_side"},
        {"stripped_warped_stem_top", "huge_fungus/stripped_warped_stem_top"}, {"sugar_cane", "reeds"},
        {"tall_grass_bottom", "double_plant_grass_bottom"}, {"tall_grass_top", "double_plant_grass_top"},
        {"tall_seagrass_bottom", "seagrass_doubletall_bottom_a"}, {"tall_seagrass_top", "seagrass_doubletall_top_a"},
        {"terracotta", "hardened_clay"}, {"torch", "torch_on"}, {"tube_coral", "coral_plant_blue"},
        {"tube_coral_block", "coral_blue"}, {"tube_coral_fan", "coral_fan_blue"}, {"turtle_egg", "turtle_egg_not_cracked"},
        {"twisting_vines", "twisting_vines_bottom"}, {"twisting_vines_plant", "twisting_vines_base"},
        {"warped_nylium", "warped_nylium_top"}, {"warped_stem", "huge_fungus/warped_stem_side"},
        {"warped_stem_top", "huge_fungus/warped_stem_top"}, {"warped_trapdoor", "huge_fungus/warped_trapdoor"},
        {"wet_sponge", "sponge_wet"}, {"white_tulip", "flower_tulip_white"}, {"wither_rose", "flower_wither_rose"},
        {"grass", "tallgrass"}, // short grass before Java 1.20.3
        {"bamboo_stage0", "bamboo_sapling"}, // no bamboo_stage_0 there
    };
    return m;
}

bool number(std::string_view s) { return s.size() == 1 && s[0] >= '0' && s[0] <= '9'; }

} // namespace

namespace detail {

// Bedrock's name for a Java block texture ("white_wool" -> "wool_colored_white"), "" when it is not a
// renamed one.
std::string renamedBlockTexture(std::string_view name) {
    auto const& flat = renamedBlocks();
    if (auto it = flat.find(name); it != flat.end()) return it->second;
    // Families: colours, candles, doors, crops, deepslate, dead coral, the dried ghast.
    static constexpr std::array<std::string_view, 16> kColours = {"white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray",
                                                                  "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black"};
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kColoured = {
        {{"_wool", "wool_colored_"}, {"_concrete", "concrete_"}, {"_concrete_powder", "concrete_powder_"},
         {"_terracotta", "hardened_clay_stained_"}, {"_glazed_terracotta", "glazed_terracotta_"}, {"_shulker_box", "shulker_top_"}}};
    for (auto colour : kColours) {
        if (!name.starts_with(colour)) continue;
        for (auto const& [suffix, prefix] : kColoured)
            if (name.substr(colour.size()) == suffix)
                return std::string(prefix) + (colour == "light_gray" ? "silver" : std::string(colour));
    }
    if (name.ends_with("candle") || name.ends_with("candle_lit")) return "candles/" + std::string(name);
    for (bool top : {true, false}) {
        std::string_view const suffix = top ? "_door_top" : "_door_bottom";
        if (!name.ends_with(suffix)) continue;
        std::string const wood(name.substr(0, name.size() - suffix.size()));
        if (wood == "crimson" || wood == "warped") return "huge_fungus/" + wood + (top ? "_door_top" : "_door_lower");
        for (std::string_view old : {"oak", "spruce", "birch", "jungle", "acacia", "dark_oak", "iron"})
            if (wood == old) return "door_" + (wood == "oak" ? std::string("wood") : wood) + (top ? "_upper" : "_lower");
    }
    if (constexpr std::string_view ghast = "dried_ghast_hydration_"; name.starts_with(ghast) && name.size() > ghast.size() + 2) {
        std::string_view side = name.substr(ghast.size() + 2);
        side = side == "north" ? "front" : side == "south" ? "back" : side == "west" ? "left" : side == "east" ? "right" : side;
        return "dried_ghast_state_" + std::string(1, char(name[ghast.size()] + 1)) + "_" + std::string(side);
    }
    if (name.find("deepslate") != std::string_view::npos)
        for (std::string_view first : {"deepslate", "cobbled_deepslate", "polished_deepslate", "cracked_deepslate", "chiseled_deepslate"})
            if (name.starts_with(first)) return "deepslate/" + std::string(name);
    if (auto at = name.rfind("_stage"); at != std::string_view::npos && number(name.substr(at + 6)))
        return std::string(name.substr(0, at)) + "_stage_" + std::string(name.substr(at + 6));
    if (name.starts_with("dead_") && name.find("coral") != std::string_view::npos)
        if (std::string const live = renamedBlockTexture(name.substr(5)); !live.empty()) return live + "_dead";
    return {};
}

} // namespace detail

std::optional<Image> bedrockAsJava(std::string const& javaTexture, std::function<std::optional<Image>(std::string const&)> const& load) {
    std::string base = javaTexture;
    if (auto slash = base.rfind('/'); slash != std::string::npos) base = base.substr(slash + 1);
    bool const block = !javaTexture.starts_with("item/");
    // Chains: Java keeps the two strips of links side by side in one picture, Bedrock in two.
    if (block && (base == "chain" || base.ends_with("_chain"))) {
        std::string const which = base == "chain" || base == "iron_chain" ? "chain" : base;
        auto              left = load(which + "2"), right = load(which + "1");
        if (left && right && left->width == right->width && left->height == right->height && left->width % 16 == 0) {
            int const strip = left->width / 16 * 3;
            for (int y = 0; y < left->height; ++y)
                for (int x = 0; x < strip; ++x)
                    left->pixels[size_t(y) * size_t(left->width) + size_t(x + strip)] = right->at(x, y);
            return left;
        }
        return load(base); // a pack's own picture under Java's name
    }
    // Java's splash potion is an empty bottle over the tinted liquid; Bedrock has only full ones.
    // What differs between the water and the healing one is liquid.
    if (javaTexture == "item/splash_potion") {
        auto       bottle = load("potion_bottle_splash");
        auto const other  = load("potion_bottle_splash_heal");
        if (bottle && other && bottle->width == other->width && bottle->height == other->height)
            for (size_t i = 0; i < bottle->pixels.size(); ++i)
                if (bottle->pixels[i] != other->pixels[i]) bottle->pixels[i] = {};
        if (bottle) return bottle;
    }
    for (auto const& name : bedrockTextureNames(javaTexture)) {
        auto img = load(name);
        if (!img || img->empty()) continue;
        if (!block || img->width != img->height) return img;
        // Pictures Bedrock keeps turned: `from` gives the pixel of its picture for one of Java's.
        int const w = img->width;
        std::pair<int, int> (*from)(int, int, int) = nullptr;
        if (name == "redstone_dust_line" && (base == "redstone_dust_line0" || base == "redstone_dust_line1"))
            from = [](int x, int y, int n) { return std::pair{n - 1 - y, x}; }; // runs east-west there, north-south in Java
        else if (name == "loom_top" && base == "loom_top") from = [](int x, int y, int n) { return std::pair{n - 1 - x, n - 1 - y}; };
        else if (name == "dried_kelp_top" && base == "dried_kelp_bottom") from = [](int x, int y, int n) { return std::pair{x, n - 1 - y}; };
        if (!from) return img;
        Image out = *img;
        for (int y = 0; y < w; ++y)
            for (int x = 0; x < w; ++x) {
                auto const [sx, sy] = from(x, y, w);
                out.pixels[size_t(y) * size_t(w) + size_t(x)] = img->at(sx, sy);
            }
        return out;
    }
    return std::nullopt;
}

} // namespace tessera::java
