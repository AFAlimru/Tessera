// 离线行为断言：规则数、关键状态、图片像素、模型依赖错误与其他问题的清单。
// 用法：bake_assert [临时目录]
#include "core/Rules.h"
#include "core/java/JavaPack.h"
#include "core/java/Profiles.h"

#include <nlohmann/json.hpp>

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
    check(result.ruleCount == 74, "rule count");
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

} // namespace

int main(int argc, char** argv) {
    fs::path const root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "tessera-bake-assert";
    std::error_code ec;
    fs::remove_all(root, ec);
    checkPositive(root / "positive");
    checkPbrIdentity(root / "pbr");
    checkProblems(root / "problems");
    checkFluids();
    checkRules();
    checkWorldStates(root / "world");
    if (failures) {
        std::cerr << "FAIL: " << failures << " check(s)\n";
        return 1;
    }
    fs::remove_all(root, ec);
    std::cout << "PASS: bake rules, stair states, pixels and dependency problems\n";
    return 0;
}
