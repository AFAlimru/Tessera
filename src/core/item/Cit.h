// Tessera - custom item textures in the OptiFine CIT format (platform independent).
//
// Pack authors write optifine/cit/**.properties as for Java (OptiFine, CIT Resewn).
// This part parses them and matches an item's facts; the game layer reads the facts
// from the item stack and swaps the icon.
#pragma once

#include <map>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tessera::cit {

struct Range {
    long lo = 0, hi = 0;
    bool percent = false; // damage given as a share of the maximum
};

// A value test: exact text, pattern (* and ?), regex, integer ranges, or presence.
struct ValueMatch {
    enum class Kind : uint8_t { Exact, Pattern, Regex, Range, Exists } kind = Kind::Exact;
    bool               ignoreCase = false;
    bool               negate     = false; // leading "!": none of the item's values may match
    bool               raw        = false; // "raw:": the value as Java writes it, quotes included
    bool               exists     = true;  // Kind::Exists: what is asked for
    std::string        text;
    std::vector<Range> ranges;
    struct Compiled;
    std::shared_ptr<Compiled const> compiled; // the regex, made once by parse()

    bool matches(std::string const& value) const; // one value as it is; "negate" is the caller's
};
using NameMatch = ValueMatch;

// One components.<path> or nbt.<path> line. All conditions of a rule must hold.
struct Condition {
    std::string path; // as Facts::component gets it
    ValueMatch  value;
};

enum class Hand : uint8_t { Any, Main, Off };

struct Rule {
    std::string              file;
    std::vector<std::string> items;  // Java ids, no "minecraft:"
    std::string              texture; // pack path of a PNG, or empty
    std::string              model;   // item model reference ("item/x") or pack path of a .json, or empty
    // The same for the forms of an item in use, by Java's name of the form ("bow_pulling_0").
    std::map<std::string, std::pair<std::string, std::string>> forms; // texture, model
    std::vector<Range>       damage, stackSize, enchantmentLevels;
    long                     damageMask = 0;  // 0 = none
    std::vector<std::string> enchantmentIds;  // Java ids, no "minecraft:"; empty with levels = any enchantment
    std::optional<NameMatch> name;
    std::vector<std::string> potions; // Java potion ids, no "minecraft:"
    std::vector<Condition>   conditions;
    Hand                     hand   = Hand::Any;
    int                      weight = 0;
    std::vector<std::string> warnings;
};

// A key or value of a .properties file without its escapes (\n \\ \: \u00a7 ...), as java.util.Properties reads it.
std::string unescape(std::string_view s);

// exists: whether the packs have a file (pack path, "assets/..."). Java tries several places for
// "texture=a/b" and "model=a/b"; without it the most likely one is taken.
std::optional<Rule> parse(std::string const& path, std::string const& text, std::string& error,
                          std::function<bool(std::string const&)> const& exists = {});

// What the game layer knows about a stack. Lookups that cost something are callbacks.
struct Facts {
    std::string                                   id; // Java-style id, no namespace
    long                                          damage = 0, maxDamage = 0, count = 1;
    std::optional<std::string>                    name;
    std::function<int(std::string const&)>        enchantLevel; // Java enchantment id -> level (0 = none)
    std::function<std::optional<std::string>()>   potion;       // Java potion id
    std::optional<std::string>                    stewEffect;   // suspicious stew: Java effect id
    bool                                          offHand = false; // drawn in the off hand (slots are main)
    // The value(s) of a component path as in Java, any of which may match; an empty list = there,
    // but not a plain value; nullopt = the item has none. Paths have no "components." and no
    // "minecraft:"; an index may be "*" (any element), and "count" is a list's size:
    //   "fireworks.flight_duration", "fireworks.explosions.0.shape", "lore.*", "instrument",
    //   "bucket_entity_data.Variant". Old nbt.* paths come as the component they became, or as
    // "nbt.<path>" when none is known. Names, potions, enchantments, damage and the stew effect
    // are answered from the fields above when this gives nullopt.
    std::function<std::optional<std::vector<std::string>>(std::string const& path)> component;
};

// Whether a path is one the game layer can be expected to answer. For these nullopt means the
// item has no such value ("!x" and exists:false then hold); for others a rule never matches.
bool knownComponent(std::string const& path);

bool matches(Rule const& rule, Facts const& facts);

} // namespace tessera::cit
