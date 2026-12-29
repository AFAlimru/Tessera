// Tessera - Java mob models and motion (OptiFine CEM, also read by Entity Model Features:
// assets/minecraft/optifine/cem/*.jem, *.jpm) turned into Bedrock's client entity files.
//
// The bones become a Bedrock geometry, the pack's maths Molang in the entity's pre_animation, and
// one animation puts the results on the bones. Bedrock's own entity definition is the base, so
// what the pack does not touch (materials, texture choice, held items) stays the game's.
#pragma once

#include "core/java/JavaPack.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tessera::entity {

struct Converted {
    std::map<std::string, std::string> files; // resource pack path -> content
    std::vector<std::string>           mobs;  // converted, by name
    std::vector<std::string>           notes; // what was left out, and why
};

// Whether the packs hold any mob models.
bool hasModels(java::Assets const& packs);
// vanilla: a file of Bedrock's own resource packs, by path ("entity/cow.entity.json").
Converted convert(java::Assets const& packs, std::function<std::optional<std::string>(std::string const&)> const& vanilla);

// Bedrock's few .tga files (24 or 32 bits a pixel, plain or run-length packed).
std::optional<java::Image> decodeTga(std::string const& bytes);
// A sheep's picture ("textures/entity/sheep/sheep", ".../sheep_baby") is skin and wool in one: the
// pack files it is made from (none for another picture), and the picture, a PNG.
std::vector<std::string>   sheepFiles(std::string const& bedrock);
std::optional<std::string> sheepPicture(std::string const& bedrock, java::Assets const& packs,
                                        std::function<std::optional<std::string>(std::string const&)> const& vanilla);

} // namespace tessera::entity
