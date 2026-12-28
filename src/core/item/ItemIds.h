// Tessera - Java item ids and Bedrock's (platform independent).
//
// Packs name items as Java does (CIT "items=", assets/minecraft/items/<id>.json); a stack has its
// Bedrock name, and for a few items the aux value says which Java item it is (bed and banner
// colours, tipped arrows). Ids are without "minecraft:" on the way out, with or without on the way in.
#pragma once

#include <optional>
#include <string>
#include <vector>

namespace tessera::itemids {

struct Bedrock {
    std::string id;
    int         aux = -1; // -1: any
    bool        operator==(Bedrock const&) const = default;
};

// The Bedrock items a Java item is, the id in use first, then ids of older versions. The same name
// when nothing differs; empty when Bedrock has no such item (spectral arrow, knowledge book...).
// Former Java names (grass, scute, chain...) count as the present ones.
std::vector<Bedrock> fromJava(std::string const& javaId);

// The Java item a Bedrock stack is; nullopt when Java has none, or for an add-on's item. An id the
// table does not know is taken to be the same in Java (items newer than the table).
std::optional<std::string> toJava(std::string const& bedrockId, int aux);

} // namespace tessera::itemids
