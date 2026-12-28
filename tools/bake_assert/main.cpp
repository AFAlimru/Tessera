// 离线行为断言：规则数、关键状态、图片像素、模型依赖错误与其他问题的清单。
// 用法：bake_assert [临时目录]
#include "core/java/JavaPack.h"
#include "core/java/Profiles.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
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
    check(result.ruleCount == 40, "rule count");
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
        if (block != "oak_stairs" && block != "stone_stairs") continue;
        for (auto const& [face, name] : rule["replace"].items()) {
            check(name.is_string(), "PBR replacement name");
            if (name.is_string()) names[block] = name.get<std::string>();
        }
    }
    check(names.contains("oak_stairs") && names.contains("stone_stairs"), "both PBR blocks present");
    if (!names.contains("oak_stairs") || !names.contains("stone_stairs")) return;
    auto const& first  = names["oak_stairs"];
    auto const& second = names["stone_stairs"];
    check(first != second, "same albedo different PBR must use distinct images");
    auto const lo = result.pbrTextures.find(first + "_n");
    auto const hi = result.pbrTextures.find(second + "_n");
    check(lo != result.pbrTextures.end() && hi != result.pbrTextures.end(), "both PBR normals baked");
    if (lo != result.pbrTextures.end()) check((lo->second.pixels[0] >> 24) == 0x40u, "first PBR height preserved");
    if (hi != result.pbrTextures.end()) check((hi->second.pixels[0] >> 24) == 0xC0u, "second PBR height preserved");
}

} // namespace

int main(int argc, char** argv) {
    fs::path const root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "tessera-bake-assert";
    std::error_code ec;
    fs::remove_all(root, ec);
    checkPositive(root / "positive");
    checkPbrIdentity(root / "pbr");
    checkProblems(root / "problems");
    if (failures) {
        std::cerr << "FAIL: " << failures << " check(s)\n";
        return 1;
    }
    fs::remove_all(root, ec);
    std::cout << "PASS: bake rules, stair states, pixels and dependency problems\n";
    return 0;
}
