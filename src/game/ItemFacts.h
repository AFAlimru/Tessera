// Tessera - what Java would say about a Bedrock stack: Java data-component values, read from the
// stack's aux value and user data. For OptiFine CIT rules and Java item definitions.
#pragma once

#include <optional>
#include <string>
#include <vector>

class ItemStackBase;

namespace tessera::game::itemfacts {

// The values at a Java component path ("fireworks.explosions.*.shape", "lore.0",
// "stored_enchantments.sharpness"), or nullopt when the stack has none or Bedrock can't tell.
//  - "minecraft:" and "~" before any part are ignored; ids come back without namespace.
//  - "*" gives one value per list entry, "<n>" one entry, "count" the list's length.
//  - Yes/no values come as two spellings, {"true", "1"} or {"false", "0"}.
//  - A path that ends on a compound or a list ("trim", "unbreakable", "bees") gives {""} when the
//    stack has it and it is not empty: enough for an "exists" test.
//  - Values Java keeps for every item (damage of tools, repair_cost) are given at their default.
// Reads the stack only: any thread that may read the stack. Never throws.
std::optional<std::vector<std::string>> component(ItemStackBase const& stack, std::string const& path);

// Bedrock aux values as Java ids (no namespace); nullopt when the value means nothing in Java.
std::optional<std::string> javaPotion(int aux);            // potion, splash_potion, lingering_potion
std::optional<std::string> javaTippedArrowPotion(int aux); // arrow; 0 is a plain arrow
std::optional<std::string> javaStewEffect(int aux);
std::optional<std::string> javaInstrument(int aux);

// Java enchantment id (no namespace) -> Bedrock's Enchant::Type, -1 when Bedrock has none (sweeping_edge).
int enchantIndex(std::string const& javaId);

} // namespace tessera::game::itemfacts
