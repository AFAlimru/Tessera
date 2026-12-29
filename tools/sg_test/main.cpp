#include "core/java/Profiles.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void check(bool value, char const* label) {
    if (!value) throw std::runtime_error(label);
}
} // namespace

// sg_test            the checks
// sg_test --dump     the block table for the newest Java version, as text
int main(int argc, char** argv) {
    using namespace tessera::java;
    try {
        profiles::loadTool(std::nullopt);
        auto const original = mappings();
        if (argc > 1 && std::string_view(argv[1]) == "--dump") {
            for (auto const& [name, states] : *original)
                for (auto const& [props, to] : states) std::cout << name << '\t' << props << '\t' << to.name << '\t' << to.states << '\n';
            return 0;
        }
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
        check(profiles::fingerprint().find("1.21.11") != std::string::npos && profiles::javaVersion() == "1.21.11", "format 75");
        check(mappings()->contains("stone") && mappings() != original, "the table is there as soon as it is asked for");
        check(!profiles::select(R"({"pack":{"pack_format":75}})"), "same pack must reuse snapshot");
        check(profiles::select(R"({"pack":{"pack_format":46}})"), "switch to 1.21.4");
        check(profiles::fingerprint() != fingerprint && original->contains("stone"), "snapshot lifetime");
        check(profiles::select(R"({"pack":{"pack_format":4}})"), "switch to 1.14.4");
        check(profiles::fingerprint().find("1.14.4") != std::string::npos, "format 4");
        check(profiles::select(std::nullopt) && profiles::fingerprint() == fingerprint, "reset missing metadata");
        check(profiles::select(R"({"pack":{"pack_format":4}})"), "switch back to 1.14.4");
        check(profiles::select(R"({"pack":{"pack_format":15,"supported_formats":[1,9999]}})"), "supported range selects latest");
        check(profiles::fingerprint() == fingerprint, "supported range latest");
        std::string const old = R"({"pack":{"pack_format":15}})", recent = R"({"pack":{"pack_format":46}})";
        check(original->at("lever").at("face=floor,facing=north,powered=true").states.find("open_bit=true") != std::string::npos, "on/off states are true/false");
        check(original->contains("chain") && original->contains("grass") && original->contains("jigsaw"), "names of older versions, and filtered blocks packs draw");
        check(profiles::newest({old, recent}) == recent, "the newest pack of the stack counts");
        check(!profiles::newest({std::nullopt, old}), "a pack without pack.mcmeta is taken as the newest version");
        check(profiles::newest({old, old}) == old, "old packs only keep their version");
        check(!profiles::newest({old, "{broken"}), "an unreadable pack.mcmeta is taken as the newest version");
        std::clog << "PASS: external SG ReleaseBlockMap, full Java source states, version isolation\n";
        return 0;
    } catch (std::exception const& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
