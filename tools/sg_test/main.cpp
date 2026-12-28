#include "core/java/Profiles.h"

#include <iostream>
#include <stdexcept>

namespace {
void check(bool value, char const* label) {
    if (!value) throw std::runtime_error(label);
}
} // namespace

int main() {
    using namespace tessera::java;
    try {
        profiles::loadTool(std::nullopt);
        auto const original = mappings();
        auto const fingerprint = profiles::fingerprint();
        std::clog << profiles::report() << '\n';
        check(!original->contains("air"), "SG dropped block must stay absent");
        check(original->at("stone").at("").name == "stone", "stone");
        check(original->contains("pale_oak_planks"), "latest mapping includes pale oak planks");
        check(original->at("oak_door").begin()->second.name == "wooden_door", "SG oak_door rename");
        auto const& stair = original->at("oak_stairs").at("facing=east,half=top,shape=inner_right,waterlogged=true");
        check(stair.states.find("minecraft:corner=inner_right") != std::string::npos, "SG corner");
        check(stair.states.find("waterlogged") == std::string::npos, "main layer must exclude water");
        check(original->at("note_block").size() > 100, "note variations");
        check(profiles::select(R"({"pack":{"min_format":[75,0]}})"), "switch to 1.21.11");
        check(profiles::fingerprint().find("1.21.11") != std::string::npos, "format 75");
        check(!profiles::select(R"({"pack":{"pack_format":75}})"), "same pack must reuse snapshot");
        check(profiles::select(R"({"pack":{"pack_format":46}})"), "switch to 1.21.4");
        check(profiles::fingerprint() != fingerprint && original->contains("stone"), "snapshot lifetime");
        check(profiles::select(R"({"pack":{"pack_format":4}})"), "switch to 1.14.4");
        check(profiles::fingerprint().find("1.14.4") != std::string::npos, "format 4");
        check(profiles::select(std::nullopt) && profiles::fingerprint() == fingerprint, "reset missing metadata");
        check(profiles::select(R"({"pack":{"pack_format":4}})"), "switch back to 1.14.4");
        check(profiles::select(R"({"pack":{"pack_format":15,"supported_formats":[1,9999]}})"), "supported range selects latest");
        check(profiles::fingerprint() == fingerprint, "supported range latest");
        std::clog << "PASS: external SG ReleaseBlockMap, full Java source states, version isolation\n";
        return 0;
    } catch (std::exception const& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
