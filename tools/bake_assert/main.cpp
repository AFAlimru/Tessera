// 离线行为断言：规则数、关键状态、图片像素、模型依赖错误与其他问题的清单。
// 用法：bake_assert [临时目录]
//       bake_assert --mobs <Java 客户端.jar> <游戏的 data/resource_packs> [放不同图片的目录]
#include "core/Rules.h"
#include "core/entity/Cem.h"
#include "core/entity/MobTextures.h"
#include "core/entity/VanillaFiles.h"
#include "core/java/JavaPack.h"
#include "core/item/Cit.h"
#include "core/item/ItemDef.h"
#include "core/java/Profiles.h"
#include "core/java/ZipAssets.h"

#include <nlohmann/json.hpp>
#include <zlib.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace tessera::java;
using Json = nlohmann::json;

namespace {

int failures = 0;

void check(bool ok, char const* what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

class DirAssets : public Assets {
public:
    explicit DirAssets(fs::path root) : mRoot(std::move(root)) {
        for (auto const& e : fs::recursive_directory_iterator(mRoot))
            if (e.is_regular_file()) {
                auto rel = fs::relative(e.path(), mRoot).generic_u8string();
                mFiles.emplace_back(rel.begin(), rel.end());
            }
    }
    std::optional<std::string> read(std::string const& path) const override {
        std::ifstream in(mRoot / fs::path(std::u8string(path.begin(), path.end())), std::ios::binary);
        if (!in) return std::nullopt;
        std::stringstream s;
        s << in.rdbuf();
        return s.str();
    }
    std::vector<std::string> list(std::string const& prefix) const override {
        std::vector<std::string> out;
        for (auto const& f : mFiles)
            if (f.starts_with(prefix)) out.push_back(f);
        return out;
    }

private:
    fs::path                 mRoot;
    std::vector<std::string> mFiles;
};

void write(fs::path const& file, std::string const& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << bytes;
}

fs::path makePack(fs::path const& root, std::string const& blockstate) {
    fs::path const pack = root / "pack";
    write(pack / "pack.mcmeta", R"({"pack":{"pack_format":75,"description":"bake assert"}})");
    write(pack / "assets/minecraft/blockstates/oak_stairs.json", blockstate);
    return pack;
}

void checkPositive(fs::path const& root) {
    constexpr uint32_t kColour = 0xFFCC8844u; // A=FF, B=CC, G=88, R=44 (R 在低字节)
    Image const        solid{16, 16, std::vector<uint32_t>(16 * 16, kColour)};
    fs::path const     pack = makePack(
        root,
        R"({"variants":{"facing=east,half=bottom,shape=straight,waterlogged=false":{"model":"minecraft:block/oak_stairs"}}})"
    );
    write(pack / "assets/minecraft/textures/block/oak_planks.png", encodePng(solid));

    DirAssets   assets(pack);
    try {
        profiles::loadTool(assets.read("pack.mcmeta"));
    } catch (std::exception const& e) {
        check(false, e.what());
        return;
    }
    BakeOptions options;
    options.pack = &assets;
    BakeResult const result = bake(options);
    check(result.problems.empty(), "positive fixture has no problems");
    // SG 的完整 Java 源态比旧 Chunker 输入清单覆盖更多属性组合。
    check(result.ruleCount == 75, "rule count"); // oak_fence shows the same planks
    check(result.textures.size() == 6, "generated image count");
    auto const blockCount = result.rulesPerBlock.find("oak_stairs");
    check(blockCount != result.rulesPerBlock.end() && blockCount->second == 1, "oak_stairs block rule count");

    auto const doc = Json::parse(result.rulesJson, nullptr, false);
    check(!doc.is_discarded() && doc["rules"].is_array() && doc["rules"].size() == result.ruleCount, "rules JSON count");
    Json blockRule, itemRule;
    int  blocks = 0, items = 0;
    for (auto const& rule : doc["rules"]) {
        if (rule.value("block", std::string{}) != "oak_stairs") continue;
        if (rule.value("item", false)) {
            itemRule = rule;
            ++items;
        } else {
            blockRule = rule;
            ++blocks;
        }
    }
    check(blocks == 1 && items == 1, "oak_stairs block and item rules");
    auto const& when = blockRule.at("when");
    check(when.at("minecraft:corner") == "none", "stair corner state");
    check(when.at("upside_down_bit").get<int>() == 0, "stair upside_down_bit state");
    check(when.at("weirdo_direction").get<int>() == 0, "stair weirdo_direction state");
    auto const& replace = blockRule.at("replace");
    check(replace.is_object() && replace.size() == 10, "stair replacement count");
    for (char const* key : {"*:down", "*:up", "*:up@1.0000", "*:west@0.0000", "*:west@0.5000"})
        check(replace.contains(key), key);
    for (auto const& [face, name] : replace.items()) {
        auto const it = result.textures.find(name.get<std::string>());
        check(it != result.textures.end(), "replacement image exists");
        if (it == result.textures.end()) continue;
        check(it->second.width == 16 && it->second.height == 16, "replacement image size");
        for (uint32_t pixel : it->second.pixels)
            if (pixel != 0 && pixel != kColour) {
                check(false, "replacement image pixels are transparent or the source colour");
                break;
            }
    }
    check(itemRule.contains("geometry") && itemRule["geometry"].is_array() && itemRule["geometry"].size() == 11,
          "oak_stairs item geometry");
}

void checkProblems(fs::path const& root) {
    fs::path const pack = root / "pack";
    write(pack / "pack.mcmeta", R"({"pack":{"pack_format":75,"description":"bake assert"}})");
    write(
        pack / "assets/minecraft/blockstates/oak_stairs.json",
        R"({"variants":{"facing=east,half=bottom,shape=straight,waterlogged=false":{"model":"minecraft:block/loop"}}})"
    );
    write(pack / "assets/minecraft/models/block/loop.json", R"({"parent":"minecraft:block/loop"})");
    DirAssets assets(pack);
    try {
        profiles::loadTool(assets.read("pack.mcmeta"));
    } catch (std::exception const& e) {
        check(false, e.what());
        return;
    }
    BakeOptions options;
    options.pack = &assets;
    BakeResult const result = bake(options);
    bool              cycle = false;
    for (auto const& problem : result.problems) cycle |= problem.find("parent cycle or depth limit") != std::string::npos;
    check(cycle, "parent cycle reported");
    auto const count = result.rulesPerBlock.find("oak_stairs");
    check(count != result.rulesPerBlock.end() && count->second == 0, "failed block has no rules");
    auto const doc = Json::parse(result.rulesJson, nullptr, false);
    check(!doc.is_discarded() && doc["rules"].is_array(), "failed fixture still returns rules JSON");
}

void checkPbrIdentity(fs::path const& root) {
    constexpr uint32_t kAlbedo = 0xFFCC8844u;
    Image const        albedo{16, 16, std::vector<uint32_t>(16 * 16, kAlbedo)};
    Image const        normalLo{16, 16, std::vector<uint32_t>(16 * 16, 0x40FF8080u)};
    Image const        normalHi{16, 16, std::vector<uint32_t>(16 * 16, 0xC0FF8080u)};
    Image const        specular{16, 16, std::vector<uint32_t>(16 * 16, 0xFFFF0000u)};
    fs::path const     pack = makePack(
        root,
        R"({"variants":{"facing=east,half=bottom,shape=straight,waterlogged=false":{"model":"minecraft:block/pbr_a"}}})"
    );
    write(pack / "assets/minecraft/blockstates/stone_stairs.json",
          R"({"variants":{"facing=east,half=bottom,shape=straight,waterlogged=false":{"model":"minecraft:block/pbr_b"}}})");
    write(pack / "assets/minecraft/models/block/pbr_a.json",
          R"({"parent":"minecraft:block/cube_all","textures":{"all":"minecraft:block/pbr_a"}})");
    write(pack / "assets/minecraft/models/block/pbr_b.json",
          R"({"parent":"minecraft:block/cube_all","textures":{"all":"minecraft:block/pbr_b"}})");
    write(pack / "assets/minecraft/textures/block/pbr_a.png", encodePng(albedo));
    write(pack / "assets/minecraft/textures/block/pbr_b.png", encodePng(albedo));
    write(pack / "assets/minecraft/textures/block/pbr_a_n.png", encodePng(normalLo));
    write(pack / "assets/minecraft/textures/block/pbr_b_n.png", encodePng(normalHi));
    write(pack / "assets/minecraft/textures/block/pbr_a_s.png", encodePng(specular));
    write(pack / "assets/minecraft/textures/block/pbr_b_s.png", encodePng(specular));
    DirAssets assets(pack);
    try {
        profiles::loadTool(assets.read("pack.mcmeta"));
    } catch (std::exception const& e) {
        check(false, e.what());
        return;
    }
    BakeOptions options;
    options.pack    = &assets;
    options.threads = 1;
    BakeResult const result = bake(options);
    check(result.problems.empty(), "PBR fixture has no problems");
    auto const doc = Json::parse(result.rulesJson, nullptr, false);
    check(!doc.is_discarded() && doc["rules"].is_array(), "PBR rules JSON");
    std::map<std::string, std::string> names;
    for (auto const& rule : doc["rules"]) {
        if (rule.value("item", false) || !rule.contains("replace")) continue;
        std::string const block = rule.value("block", std::string{});
        for (auto const& [face, name] : rule["replace"].items()) {
            check(name.is_string(), "PBR replacement name");
            if (name.is_string()) names[block] = name.get<std::string>();
        }
    }
    check(names.size() == 2, "both PBR blocks present");
    if (names.size() != 2) return;
    auto const first  = names.begin()->second;
    auto const second = std::next(names.begin())->second;
    check(first != second, "same albedo different PBR must use distinct images");
    std::set<unsigned> heights;
    for (auto const& name : {first, second}) {
        auto const it = result.pbrTextures.find(name + "_n");
        check(it != result.pbrTextures.end(), "both PBR normals baked");
        if (it != result.pbrTextures.end()) heights.insert(it->second.pixels[0] >> 24);
    }
    check(heights == std::set<unsigned>{0x40u, 0xC0u}, "both preserved PBR heights kept distinct");
}

// Water and lava strips: the times, order and blending of their .mcmeta (no files needed).
void checkFluids() {
    tessera::java::Image strip;
    strip.width = 2, strip.height = 8; // four pictures: red 0, 40, 80, 120
    for (unsigned k = 0; k < 4; ++k) strip.pixels.insert(strip.pixels.end(), 4, 0xFF000000u | k * 40u);
    auto const reds = [&](std::string const& meta, int ticks, bool blend) {
        auto const       out = tessera::java::fluidStrip(strip, meta);
        std::vector<int> r;
        check(out.ticks == ticks, "fluid ticks");
        check(out.blend == blend, "fluid blending");
        check(out.image.width == 2 && out.image.pixels.size() == size_t(out.image.width) * size_t(out.image.height), "fluid strip size");
        for (size_t i = 0; i < out.image.pixels.size(); i += 4) r.push_back(int(out.image.pixels[i] & 0xFF));
        return r;
    };
    using V = std::vector<int>;
    check(reds(R"({"animation":{"frametime":3}})", 3, false) == V{0, 40, 80, 120}, "fluid: one time for all");
    check(reds(R"({"animation":{"frametime":2,"frames":[0,1,2,1]}})", 2, false) == V{0, 40, 80, 40}, "fluid: its own order");
    check(reds(R"({"animation":{"interpolate":true,"frametime":5}})", 5, true) == V{0, 40, 80, 120}, "fluid: blended");
    check(reds(R"({"animation":{"frametime":2,"frames":[0,{"index":1,"time":6}]}})", 2, false) == V{0, 40, 40, 40}, "fluid: unequal times");
    check(reds(R"({"animation":{"interpolate":true,"frametime":2,"frames":[0,{"index":2,"time":4}]}})", 2, true) == V{0, 80, 40}, "fluid: unequal times, blended");
    check(reds(R"({"animation":{}})", 1, false) == V{0, 40, 80, 120}, "fluid: Java's default time");
    check(reds("", 0, false) == V{0, 40, 80, 120}, "fluid: no .mcmeta keeps the game's speed");
    check(reds(R"({"animation":{"frames":[2]}})", 0, false) == V{80}, "fluid: one picture stands still");
    check(reds(R"({"animation":{"frames":[0,{"index":1,"time":999}]}})", 4, false).size() == 250, "fluid: a long round stays short enough");
    strip.height = 7;
    check(tessera::java::fluidStrip(strip, "").image.empty(), "fluid: not a strip of squares");
}

// A value of the wrong type costs its own rule, not the file (and never throws).
void checkRules() {
    auto const set = tessera::RuleSet::parse(R"({"rules":[
        {"block":"a","replace":{"*":"x"}},
        {"block":"b","geometry":[{"t":"x","p":[0,0,0,0,0,0,0,0,0,0,0,0],"uv":[0,0,0,0,0,0,0,0],"s":1}]},
        {"block":"b","geometry":[{"t":"x","p":["0",0,0,0,0,0,0,0,0,0,0,0],"uv":[0,0,0,0,0,0,0,0]}]},
        {"block":"b","replace":{"*":"x"},"pick":["0",1,2]},
        {"block":"c","replace":{"*":"y"}}]})");
    check(set.rules.size() == 2 && set.hasBlock("minecraft:a") && set.hasBlock("minecraft:c"), "rules around bad ones count");
    check(set.warnings.size() == 3, "each bad rule is reported");

    // Rules baked from Java packs come after the pack's own, whatever the pack's file is like.
    std::string const baked = R"({"rules":[{"block":"a","replace":{"*":"java"}},{"block":"j","replace":{"*":"java"}}]})";
    auto const        both  = tessera::RuleSet::parse(R"({"rules":[{"block":"a","replace":{"*":"own"}}]})", baked);
    check(both.rules.size() == 3 && both.generated == 2 && both.warnings.empty(), "own and baked rules");
    check(both.rulesFor("minecraft:a").size() == 2 && both.rulesFor("minecraft:a")[0] == 0, "the pack's own rule is first");
    auto const only = tessera::RuleSet::parse({}, baked);
    check(only.rules.size() == 2 && only.warnings.empty(), "baked rules without a file of the pack's own");
    auto const broken = tessera::RuleSet::parse("{", baked);
    check(broken.rules.size() == 2 && broken.warnings.size() == 1, "baked rules beside a broken file");

    auto const leaves = tessera::RuleSet::parse(R"({"rules":[
        {"block":"l","when":{"tessera:distance":1,"p":true},"replace":{"*":"green"}},
        {"block":"l","when":{"tessera:distance":2,"p":true},"replace":{"*":"green"}},
        {"block":"l","when":{"tessera:distance":7,"p":true},"replace":{"*":"brown"}},
        {"block":"n","replace":{"*":"leaf_{tessera:distance}"}}]})");
    auto const look = [&](char const* block, int d) { return leaves.lookHash(block, "tessera:distance", d); };
    check(look("minecraft:l", 1) == look("minecraft:l", 2), "distances drawn alike");
    check(look("minecraft:l", 1) != look("minecraft:l", 7), "distances drawn differently");
    check(look("minecraft:n", 1) != look("minecraft:n", 2), "distance in a texture name");
}

// Java states Bedrock keeps nowhere: each value gets a rule of its own.
void checkWorldStates(fs::path const& root) {
    fs::path const pack = root / "pack";
    write(pack / "pack.mcmeta", R"({"pack":{"pack_format":75,"description":"bake assert"}})");
    write(pack / "assets/minecraft/blockstates/grass_block.json",
          R"({"variants":{"snowy=false":{"model":"minecraft:block/w_a"},"snowy=true":{"model":"minecraft:block/w_b"}}})");
    write(pack / "assets/minecraft/blockstates/repeater.json",
          R"({"variants":{"locked=false":{"model":"minecraft:block/w_a"},"locked=true":{"model":"minecraft:block/w_b"}}})");
    for (auto const& [name, colour] : {std::pair{"w_a", 0xFF0000FFu}, std::pair{"w_b", 0xFFFFFFFFu}}) {
        write(pack / "assets/minecraft/models/block" / (std::string(name) + ".json"),
              std::string(R"({"parent":"minecraft:block/cube_all","textures":{"all":"minecraft:block/)") + name + "\"}}");
        write(pack / "assets/minecraft/textures/block" / (std::string(name) + ".png"),
              encodePng(Image{16, 16, std::vector<uint32_t>(16 * 16, colour)}));
    }
    DirAssets assets(pack);
    try {
        profiles::loadTool(assets.read("pack.mcmeta"));
    } catch (std::exception const& e) {
        check(false, e.what());
        return;
    }
    BakeOptions options;
    options.pack = &assets;
    BakeResult const result = bake(options);
    auto const       doc    = Json::parse(result.rulesJson, nullptr, false);
    for (auto const& [block, key] : {std::pair{"grass_block", "tessera:snowy"}, std::pair{"unpowered_repeater", "tessera:locked"}}) {
        std::map<bool, std::set<std::string>> images;
        for (auto const& rule : doc["rules"])
            if (rule.value("block", std::string{}) == block && rule.contains("when") && rule["when"].contains(key))
                images[rule["when"][key].get<bool>()].insert(rule["replace"].dump());
        check(images.size() == 2 && images[false] != images[true], key);
    }
}

// Fences and bars, a namespace of the pack's own, many random looks, 1.21.11's turns.
void checkShapes(fs::path const& root) {
    fs::path const pack = root / "pack";
    auto const     put  = [&](std::string const& path, std::string const& text) { write(pack / "assets" / path, text); };
    auto const     png  = [](uint32_t colour) { return encodePng(Image{16, 16, std::vector<uint32_t>(16 * 16, colour)}); };
    write(pack / "pack.mcmeta", R"({"pack":{"pack_format":75,"description":"bake assert"}})");
    put("minecraft/textures/block/spruce_planks.png", png(0xFF336699u)); // Java's shape: the picture only
    put("mypack/textures/block/own.png", png(0xFF00FF00u));
    put("mypack/models/block/bar.json",
        R"({"textures":{"t":"mypack:block/own"},"elements":[{"from":[7,0,0],"to":[9,16,8],"faces":{"up":{"texture":"#t"},"west":{"texture":"#t"}}}]})");
    put("minecraft/blockstates/iron_bars.json",
        R"({"multipart":[{"when":{"north":"true"},"apply":{"model":"mypack:block/bar"}},{"when":{"east":"true"},"apply":{"model":"mypack:block/bar","y":90}}]})");
    std::string many;
    for (int i = 0; i < 12; ++i) {
        std::string const n = "look" + std::to_string(i);
        put("minecraft/textures/block/" + n + ".png", png(0xFF000000u + uint32_t(i + 1) * 20));
        put("minecraft/models/block/" + n + ".json", R"({"parent":"block/cube_all","textures":{"all":"block/)" + n + "\"}}");
        many += (i ? "," : "") + (R"({"model":"block/)" + n + "\"}");
    }
    put("minecraft/blockstates/bedrock.json", R"({"variants":{"":[)" + many + "]}}");
    // A box from the middle up, turned 90 degrees about x, then about y; "z" of the variant after that.
    auto const turned = [&](std::string const& block, std::string const& rotation, std::string const& variant) {
        put("minecraft/models/block/" + block + "_t.json",
            R"({"textures":{"t":"mypack:block/own"},"elements":[{"from":[8,8,8],"to":[10,16,12],"rotation":)" + rotation
                + R"(,"faces":{"up":{"texture":"#t"}}}]})");
        put("minecraft/blockstates/" + block + ".json",
            R"({"variants":{"":{"model":"minecraft:block/)" + block + "_t\"" + variant + "}}}");
    };
    turned("dirt", R"({"origin":[8,8,8],"x":90,"y":90,"z":0})", "");
    turned("stone", R"({"origin":[8,8,8],"x":0,"y":0,"z":0})", R"(,"z":90)");
    // Light: an element's own, and OptiFine's x_e.png over x.png.
    put("minecraft/optifine/emissive.properties", "# comment\nsuffix.emissive = _e\n");
    put("minecraft/textures/block/gold_block_e.png", png(0xFFFFFFFFu));
    put("minecraft/textures/block/gold_block.png", png(0xFF102030u));
    put("minecraft/models/block/glow.json",
        R"({"textures":{"t":"mypack:block/own"},"elements":[{"from":[0,0,0],"to":[16,16,16],"light_emission":9,"faces":{"up":{"texture":"#t"}}}]})");
    put("minecraft/blockstates/glowstone.json", R"({"variants":{"":{"model":"block/glow"}}})");
    turned("clay", R"({"origin":[8,8,8],"x":0,"y":45,"z":0,"rescale":true})", "");

    DirAssets assets(pack);
    try {
        profiles::loadTool(assets.read("pack.mcmeta"));
    } catch (std::exception const& e) {
        check(false, e.what());
        return;
    }
    BakeOptions options;
    options.pack            = &assets;
    BakeResult const result = bake(options);
    auto const       doc    = Json::parse(result.rulesJson, nullptr, false);
    int              fences = 0, bars = 0, looks = 0;
    std::map<std::string, Json> only;
    for (auto const& rule : doc["rules"]) {
        if (rule.value("item", false)) continue;
        auto const block = rule.value("block", std::string{});
        if (block == "spruce_fence") {
            ++fences;
            check(!rule.contains("geometry") && !rule.contains("when") && rule["replace"].contains("~"), "a fence takes the picture");
        } else if (block == "iron_bars") {
            ++bars;
            check(rule.contains("geometry") && rule["when"].contains("minecraft:connection_north"), "bars in the pack's shape");
        } else if (block == "bedrock") ++looks;
        else only[block] = rule;
    }
    check(fences == 1 && bars > 1, "fence and bars rules");
    check(looks == 12, "more than eight random looks");
    // The middle of the only face, in pixels.
    auto const middle = [&](char const* block) {
        std::array<double, 3> m{};
        auto const& g = only[block]["geometry"];
        if (g.is_array() && g.size() == 1)
            for (size_t i = 0; i < 12; ++i) m[i % 3] += g[0]["p"][i].get<double>() * 4;
        for (auto& v : m) v = std::round(v * 100) / 100;
        return m;
    };
    using V = std::array<double, 3>;
    check(middle("dirt") == V{16, 6, 7}, "a turn about x, then y");
    check(middle("stone") == V{16, 7, 10}, "a variant turned about z");
    auto const& gold = only["gold_block"]["geometry"];
    check(gold.is_array() && gold.size() == 12, "a glowing picture over every face");
    int lit = 0;
    if (gold.is_array())
        for (auto const& q : gold) lit += q.value("l", 0) == 15 && !q.value("s", true);
    check(lit == 6, "glowing faces are in full light");
    auto const& glow = only["glowstone"]["geometry"];
    check(glow.is_array() && glow.size() == 1 && glow[0].value("l", 0) == 9, "light_emission");
    auto const& clay = only["clay"]["geometry"];
    check(clay.is_array() && clay.size() == 1, "rescaled face");
    if (clay.is_array() && clay.size() == 1) { // the corner 2 pixels along x and 4 along z: 45 degrees, then as far as before
        double x = -99;
        for (size_t i = 0; i < 4; ++i) x = std::max(x, clay[0]["p"][i * 3].get<double>() * 16);
        check(std::abs(x - 14) < 1e-3, "rescale fills the block");
    }
}

} // namespace

// Mob, armour and chest pictures: Java's own, made into Bedrock's, must come out as Bedrock's own.
// (Needs both games, so it is not part of the plain run.)
int compareMobs(fs::path const& jar, fs::path const& gamePacks, std::optional<fs::path> const& out) {
    ZipAssets const               java(jar);
    tessera::entity::VanillaFiles game(gamePacks);
    auto const                    read = [&](std::string const& f) { return game.read(f); };
    int                           bad = 0, all = 0;
    for (auto const& name : tessera::entity::mobTextures()) {
        auto const made = tessera::entity::mobTexture(name, java, read);
        auto const tga  = read(name + ".tga"), png = read(name + ".png");
        auto const own  = tga ? tessera::entity::decodeTga(*tga) : png ? decodePng(*png) : std::nullopt;
        ++all;
        double same = 0, seen = 0;
        if (made && own && made->width == own->width && made->height == own->height)
            for (size_t i = 0; i < own->pixels.size(); ++i) {
                uint32_t const a = made->pixels[i], b = own->pixels[i];
                if (!(b >> 24)) continue;
                ++seen;
                bool near = true;
                for (int s = 0; s < 32; s += 8) near &= std::abs(int(a >> s & 255) - int(b >> s & 255)) <= 8;
                same += near;
            }
        if (seen > 0 && same / seen >= .97) continue;
        if (out && made && own) std::ofstream(*out / (name.substr(name.rfind('/') + 1) + "_a.png"), std::ios::binary) << encodePng(*made), std::ofstream(*out / (name.substr(name.rfind('/') + 1) + "_b.png"), std::ios::binary) << encodePng(*own);
        ++bad;
        std::cout << name << ": " << (!made ? "not made" : !own ? "not in the game" : std::to_string(seen ? same / seen : 0)) << "\n";
    }
    std::cout << all - bad << " of " << all << " mob pictures as the game's own\n";
    return bad ? 1 : 0;
}

void checkMobPictures(fs::path const& root) {
    using namespace tessera::entity;
    auto const put = [&](std::string const& name, Image const& image) {
        fs::path const to = root / ("assets/minecraft/textures/entity/" + name + ".png");
        fs::create_directories(to.parent_path());
        std::ofstream(to, std::ios::binary) << encodePng(image);
    };
    auto const plain = [](int w, int h, uint32_t c) { return Image{w, h, std::vector<uint32_t>(size_t(w) * size_t(h), c)}; };
    // A chest twice as fine: a mark on the lid's back (Java) shows on its front, upside down.
    Image chest = plain(128, 128, 0xFF202020u);
    chest.pixels[size_t(28) * 128 + 84] = 0xFF0000FFu;
    put("chest/normal", chest);
    // An older name, and a pack's empty texel where the game's picture has something.
    Image spider = plain(64, 32, 0xFF112233u);
    spider.pixels[5] = 0;
    put("cow/temperate_cow", plain(64, 64, 0xFF445566u));
    put("spider/spider", spider);
    DirAssets const packs(root);
    auto const      game = [&](std::string const& f) -> std::optional<std::string> {
        if (f == "textures/entity/spider/spider.png") return encodePng(plain(64, 32, 0x05AABBCCu));
        return std::nullopt;
    };
    auto const made = mobTexture("textures/entity/chest/normal", packs, game);
    check(made && made->width == 128 && made->at(28 + 27, 28 + 9) == 0xFF0000FFu, "chest front from Java's back, upside down");
    auto const cow = mobTexture("textures/entity/cow/cow_v2", packs, game);
    check(cow && cow->at(3, 3) == 0xFF445566u, "mob picture under its older name");
    auto const made2 = mobTexture("textures/entity/spider/spider", packs, game);
    check(made2 && made2->at(0, 0) == 0x05112233u && made2->at(5, 0) == 0x05AABBCCu, "the game's alpha and what the pack leaves out");
    check(!mobTexture("textures/entity/pig/pig_v3", packs, game), "no pack picture, no texture");
    check(mobTextureFiles("textures/entity/nothing").empty(), "unknown texture left alone");
}

// Bows, crossbows and fishing rods in use: Java's own definitions, and the forms of a CIT rule.
void checkItemsInUse() {
    using namespace tessera;
    auto const shown   = [&](char const* item, std::optional<float> drawn, bool cast) -> std::string {
        std::string const path = std::string("assets/minecraft/items/") + item + ".json";
        auto const        text = readVanilla(nullptr, path);
        std::string       error;
        auto const        def = text ? itemdef::parse(path, *text, error) : std::nullopt;
        if (!def) return "no definition";
        cit::Facts facts;
        facts.id = item;
        itemdef::Context ctx;
        ctx.facts = &facts, ctx.drawn = drawn, ctx.cast = cast;
        auto const set = itemdef::pick(*def, ctx);
        return set && set->size() == 1 ? itemdef::splitSpec(set->front()).model : "none";
    };
    check(shown("bow", std::nullopt, false) == "item/bow" && shown("bow", .25f, false) == "item/bow_pulling_0"
              && shown("bow", .75f, false) == "item/bow_pulling_1" && shown("bow", 1.f, false) == "item/bow_pulling_2", "bow being drawn");
    check(shown("crossbow", std::nullopt, false) == "item/crossbow" && shown("crossbow", .75f, false) == "item/crossbow_pulling_1"
              && shown("crossbow", 1.f, false) == "item/crossbow_pulling_2", "crossbow being drawn");
    check(shown("fishing_rod", std::nullopt, false) == "item/fishing_rod" && shown("fishing_rod", std::nullopt, true) == "item/fishing_rod_cast",
          "fishing rod cast");
    std::string error;
    auto const  rule = cit::parse("assets/minecraft/optifine/cit/a/b.properties", "type=item\nitems=bow\ntexture.bow=x\ntexture.bow_pulling_1=y\n", error);
    check(rule && rule->texture.ends_with("/x.png") && rule->forms.size() == 1 && rule->forms.at("bow_pulling_1").first.ends_with("/y.png"),
          "CIT rule with forms");
}

void checkHalved() {
    Image image{4, 2, {0xFF000010u, 0xFF000030u, 0, 0, 0xFF000010u, 0xFF000030u, 0xFF0000F0u, 0}};
    Image const half = halved(image, false);
    check(half.width == 2 && half.height == 1 && half.at(0, 0) == 0xFF000020u && half.at(1, 0) == 0x000000F0u, "a picture at half its size");
    // A 2x2 picture at (3, 2) of an 8x4 atlas: it touches two pixels of the half-size level and one of the next.
    std::vector<uint32_t> atlas(32, 0xFF000000u), small(8, 7u), smaller(2, 7u);
    for (int const at : {19, 20, 27, 28}) atlas[size_t(at)] = 0xFF000040u;
    shrinkRegion(atlas.data(), 8, 4, 3, 2, 2, 2, 1, small.data());
    shrinkRegion(atlas.data(), 8, 4, 3, 2, 2, 2, 2, smaller.data());
    check(small == std::vector<uint32_t>{7u, 7u, 7u, 7u, 7u, 0xFF000020u, 0xFF000020u, 7u} && smaller == std::vector<uint32_t>{0xFF000008u, 0xFF000008u},
          "the smaller levels of an atlas around a changed picture");
}

// What a damaged or hostile pack may hold: pictures of gigabytes, and zips that break off.
void checkInputs(fs::path const& root) {
    auto const big  = [](uint32_t v) { return std::string{char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; };
    auto const sum  = [](std::string const& s) { return uint32_t(crc32(0, reinterpret_cast<Bytef const*>(s.data()), uInt(s.size()))); };
    auto const grey = [&](uint32_t w, uint32_t h) { // one bit a pixel: a small file whatever its size
        std::string const raw((w + 7) / 8 * size_t(h) + h, '\0');
        uLongf            n = compressBound(uLong(raw.size()));
        std::string       packed(n, '\0');
        compress2(reinterpret_cast<Bytef*>(packed.data()), &n, reinterpret_cast<Bytef const*>(raw.data()), uLong(raw.size()), 1);
        packed.resize(n);
        auto const chunk = [&](std::string const& body) { return big(uint32_t(body.size() - 4)) + body + big(sum(body)); };
        return std::string("\x89PNG\r\n\x1a\n") + chunk("IHDR" + big(w) + big(h) + std::string("\1\0\0\0\0", 5)) + chunk("IDAT" + packed) + chunk("IEND");
    };
    auto const small = decodePng(grey(64, 32));
    check(small && small->width == 64 && small->height == 32, "a grey picture");
    auto const tall = decodePng(grey(128, 128 * 256));
    check(tall && tall->height == 128 * 256, "a long strip of frames");
    check(!decodePng(grey(12000, 9000)), "a picture of 108 million pixels is not read");
    check(!decodePng(grey(16, 16).substr(0, 20)) && !decodePng(""), "a picture that breaks off");

    auto const le = [](uint32_t v, int bytes) {
        std::string s;
        for (int i = 0; i < bytes; ++i) s += char(v >> (8 * i));
        return s;
    };
    struct Zip {
        std::string files, list, end;
    };
    auto const zip = [&](std::initializer_list<std::pair<std::string, std::string>> entries, std::string const& comment = {}) {
        Zip z;
        for (auto const& [name, body] : entries) {
            std::string const same = le(0, 8) + le(sum(body), 4) + le(uint32_t(body.size()), 4) + le(uint32_t(body.size()), 4) + le(uint32_t(name.size()), 2);
            z.list += le(0x02014b50, 4) + le(20, 2) + le(20, 2) + same + le(0, 12) + le(uint32_t(z.files.size()), 4) + name;
            z.files += le(0x04034b50, 4) + le(20, 2) + same + le(0, 2) + name + body;
        }
        z.end = le(0x06054b50, 4) + le(0, 4) + le(uint32_t(entries.size()), 2) + le(uint32_t(entries.size()), 2) + le(uint32_t(z.list.size()), 4)
              + le(uint32_t(z.files.size()), 4) + le(uint32_t(comment.size()), 2) + comment;
        return z;
    };
    auto       open = [&, n = 0](std::string const& bytes) mutable {
        fs::path const file = root / ("z" + std::to_string(n++) + ".zip");
        write(file, bytes);
        return std::make_unique<ZipAssets>(file, "");
    };
    Zip const  two  = zip({{"a.txt", "one"}, {"b.txt", "two"}});
    auto const good = open(two.files + two.list + two.end);
    check(good->ok() && good->read("a.txt") == "one" && good->read("b.txt") == "two", "a zip");
    Zip const note = zip({{"a.txt", "one"}}, "see " + le(0x06054b50, 4) + std::string(30, 'x'));
    check(open(note.files + note.list + note.end)->read("a.txt") == "one", "a zip whose comment holds the end mark");
    check(open(two.files + two.list + two.end + "tail")->read("a.txt") == "one", "a zip with something after its end");
    std::string torn = two.list;
    torn[torn.size() / 2] = 'X'; // the second entry's mark
    check(!open(two.files + torn + two.end)->ok(), "a zip whose list of files is damaged");
    std::string wrong = two.files;
    wrong[wrong.size() - 1] = 'X';
    check(!open(wrong + two.list + two.end)->read("b.txt"), "a file whose checksum is wrong");
    check(!open((two.files + two.list + two.end).substr(0, 60))->ok(), "a zip that breaks off");
}

int main(int argc, char** argv) {
    if (argc >= 4 && std::string(argv[1]) == "--mobs") return compareMobs(argv[2], argv[3], argc > 4 ? std::optional<fs::path>(argv[4]) : std::nullopt);
    fs::path const root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "tessera-bake-assert";
    std::error_code ec;
    fs::remove_all(root, ec);
    checkPositive(root / "positive");
    checkPbrIdentity(root / "pbr");
    checkProblems(root / "problems");
    checkFluids();
    checkRules();
    checkWorldStates(root / "world");
    checkShapes(root / "shapes");
    checkMobPictures(root / "mobs");
    checkItemsInUse();
    checkHalved();
    checkInputs(root / "inputs");
    if (failures) {
        std::cerr << "FAIL: " << failures << " check(s)\n";
        return 1;
    }
    fs::remove_all(root, ec);
    std::cout << "PASS: bake rules, stair states, pixels and dependency problems\n";
    return 0;
}
