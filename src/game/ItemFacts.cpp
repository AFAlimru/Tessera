#include "game/ItemFacts.h"

#include "core/item/ItemIds.h"

#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/CompoundTagVariant.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemInstance.h"
#include "mc/world/item/ItemStackBase.h"
#include "mc/world/level/block/Block.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <iterator>
#include <utility>

namespace tessera::game::itemfacts {
namespace {

using Values = std::vector<std::string>;
using Result = std::optional<Values>;

// Java enchantment ids in Bedrock's Enchant::Type order.
constexpr char const* kEnchants[] = {
    "protection", "fire_protection", "feather_falling", "blast_protection", "projectile_protection", "thorns",
    "respiration", "depth_strider", "aqua_affinity", "sharpness", "smite", "bane_of_arthropods", "knockback",
    "fire_aspect", "looting", "efficiency", "silk_touch", "unbreaking", "fortune", "power", "punch", "flame",
    "infinity", "luck_of_the_sea", "lure", "frost_walker", "mending", "binding_curse", "vanishing_curse", "impaling",
    "riptide", "loyalty", "channeling", "multishot", "piercing", "quick_charge", "soul_speed", "swift_sneak",
    "wind_burst", "density", "breach", "lunge",
};
constexpr int kMultishot = 33;

// Java potion ids by Bedrock's potion aux value. 2 is Bedrock's extended mundane potion and 36 its
// Potion of Decay: Java has neither ("mundane" is the nearest, "wither" is no Java potion id).
constexpr char const* kPotions[] = {
    "water", "mundane", "mundane", "thick", "awkward", "night_vision", "long_night_vision", "invisibility",
    "long_invisibility", "leaping", "long_leaping", "strong_leaping", "fire_resistance", "long_fire_resistance",
    "swiftness", "long_swiftness", "strong_swiftness", "slowness", "long_slowness", "water_breathing",
    "long_water_breathing", "healing", "strong_healing", "harming", "strong_harming", "poison", "long_poison",
    "strong_poison", "regeneration", "long_regeneration", "strong_regeneration", "strength", "long_strength",
    "strong_strength", "weakness", "long_weakness", "wither", "turtle_master", "long_turtle_master",
    "strong_turtle_master", "slow_falling", "long_slow_falling", "strong_slowness", "wind_charged", "weaving",
    "oozing", "infested", "freezing", "long_freezing",
};
// Java effect ids by Bedrock's suspicious stew aux value (SuspiciousStewItem::SuspiciousStewType).
constexpr char const* kStewEffects[] = {
    "night_vision", "jump_boost", "weakness", "blindness", "poison", "saturation", "saturation",
    "fire_resistance", "regeneration", "wither", "night_vision", "blindness", "nausea",
};
constexpr char const* kInstruments[] = {
    "ponder_goat_horn", "sing_goat_horn", "seek_goat_horn", "feel_goat_horn",
    "admire_goat_horn", "call_goat_horn", "yearn_goat_horn", "dream_goat_horn",
};
constexpr char const* kFireworkShapes[] = {"small_ball", "large_ball", "star", "creeper", "burst"};
// Java's firework colours by Bedrock's colour byte (0 black ... 15 white).
constexpr int kFireworkColors[] = {
    1973019, 11743532, 3887386, 5320730, 2437522, 8073150, 2651799, 11250603,
    4408131, 14188952, 4312372, 14602026, 6719955, 12801229, 15435844, 15790320,
};
// Java dye order. Beds and tropical fish count this way, banners and shields from the other end.
constexpr char const* kDyes[] = {
    "white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray",
    "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black",
};
constexpr char const* kFishPatterns[2][6] = {
    {"kob", "sunstreak", "snooper", "dasher", "brinely", "spotty"},
    {"flopper", "stripey", "glitter", "blockfish", "betty", "clayfish"},
};
// Axolotl colours: Bedrock counts lucy, cyan, gold, wild, blue; Java lucy, wild, gold, cyan, blue.
struct Axolotl {
    char const*      name;
    char const*      javaVariant;
    std::string_view colorId; // Bedrock's name of the colour in the bucket's data
};
constexpr Axolotl kAxolotls[] = {
    {"lucy", "0", "item.axolotlColorLucy.name"}, {"cyan", "3", "item.axolotlColorCyan.name"},
    {"gold", "2", "item.axolotlColorGold.name"}, {"wild", "1", "item.axolotlColorWild.name"},
    {"blue", "4", "item.axolotlColorBlue.name"},
};
using Pair = std::pair<std::string_view, char const*>;
constexpr Pair kBannerPatterns[] = {
    {"b", "base"}, {"bs", "stripe_bottom"}, {"ts", "stripe_top"}, {"ls", "stripe_left"}, {"rs", "stripe_right"},
    {"cs", "stripe_center"}, {"ms", "stripe_middle"}, {"drs", "stripe_downright"}, {"dls", "stripe_downleft"},
    {"ss", "small_stripes"}, {"cr", "cross"}, {"sc", "straight_cross"}, {"ld", "diagonal_left"},
    {"rud", "diagonal_right"}, {"lud", "diagonal_up_left"}, {"rd", "diagonal_up_right"}, {"vh", "half_vertical"},
    {"vhr", "half_vertical_right"}, {"hh", "half_horizontal"}, {"hhb", "half_horizontal_bottom"},
    {"bl", "square_bottom_left"}, {"br", "square_bottom_right"}, {"tl", "square_top_left"},
    {"tr", "square_top_right"}, {"bt", "triangle_bottom"}, {"tt", "triangle_top"}, {"bts", "triangles_bottom"},
    {"tts", "triangles_top"}, {"mc", "circle"}, {"mr", "rhombus"}, {"bo", "border"}, {"cbo", "curly_border"},
    {"bri", "bricks"}, {"gra", "gradient"}, {"gru", "gradient_up"}, {"cre", "creeper"}, {"sku", "skull"},
    {"flo", "flower"}, {"moj", "mojang"}, {"glb", "globe"}, {"pig", "piglin"}, {"flw", "flow"}, {"gus", "guster"},
};

template <size_t N>
std::optional<std::string> at(char const* const (&table)[N], int64_t i) {
    if (i < 0 || i >= int64_t(N)) return std::nullopt;
    return std::string(table[i]);
}
template <size_t N>
char const* find(Pair const (&table)[N], std::string_view key) {
    for (auto const& [k, v] : table)
        if (k == key) return v;
    return nullptr;
}

std::string_view bare(std::string_view id) {
    if (id.starts_with("minecraft:")) id.remove_prefix(10);
    else if (id.starts_with('~')) id.remove_prefix(1);
    return id;
}

// The parts of a path; reading past the end gives "".
struct Path {
    std::array<std::string_view, 8> parts{};
    size_t                          size = 0, first = 0;

    explicit Path(std::string_view s) {
        while (!s.empty() && size < parts.size()) {
            size_t const end = s.find_first_of(".[]");
            if (auto part = bare(s.substr(0, end)); !part.empty()) parts[size++] = part;
            if (end == std::string_view::npos) break;
            s.remove_prefix(end + 1);
        }
    }
    std::string_view operator[](size_t i) const { return first + i < size ? parts[first + i] : std::string_view{}; }
    bool             done() const { return first >= size; }
    Path             next(size_t n = 1) const {
        Path p   = *this;
        p.first += n;
        return p;
    }
};

// Tag reading: a missing tag or one of another type gives null / nullopt.
template <class T>
T const* child(CompoundTag const* tag, std::string_view name) {
    if (!tag) return nullptr;
    auto const it = tag->mTags.find(name);
    return it == tag->mTags.end() ? nullptr : std::get_if<T>(&it->second.mTagStorage);
}
std::optional<int64_t> number(CompoundTag const* tag, std::string_view name) {
    if (!tag) return std::nullopt;
    auto const it = tag->mTags.find(name);
    if (it == tag->mTags.end()) return std::nullopt;
    auto const& v = it->second.mTagStorage;
    if (auto* b = std::get_if<ByteTag>(&v)) return b->data;
    if (auto* s = std::get_if<ShortTag>(&v)) return s->data;
    if (auto* i = std::get_if<IntTag>(&v)) return i->data;
    if (auto* l = std::get_if<Int64Tag>(&v)) return l->data;
    return std::nullopt;
}
std::string_view text(CompoundTag const* tag, std::string_view name) {
    auto const* s = child<StringTag>(tag, name);
    return s ? std::string_view(static_cast<std::string const&>(*s)) : std::string_view{};
}
size_t length(ListTag const* list) { return list ? list->size() : 0; }
template <class T>
T const* entry(ListTag const& list, size_t i, Tag::Type type) {
    Tag const* t = list[i].get();
    return t && t->getId() == type ? static_cast<T const*>(t) : nullptr;
}
CompoundTag const* compound(ListTag const& list, size_t i) { return entry<CompoundTag>(list, i, Tag::Compound); }

Result one(std::string value) {
    Values v;
    v.push_back(std::move(value));
    return v;
}
Result one(std::optional<std::string> value) { return value ? one(std::move(*value)) : std::nullopt; }
Result one(int64_t value) { return one(std::to_string(value)); }
Result present(bool yes) { return yes ? one(std::string{}) : std::nullopt; }
Result flag(bool value) { return value ? Values{"true", "1"} : Values{"false", "0"}; }

// A list of n entries at p: "", "count", "*" or an index, then what get(i, rest) says of an entry.
template <class F>
Result each(Path const& p, size_t n, F&& get) {
    auto const key = p[0];
    if (key.empty()) return present(n > 0);
    if (key == "count") return one(int64_t(n));
    if (key == "*") {
        Values all;
        for (size_t i = 0; i < n; ++i)
            if (Result r = get(i, p.next())) std::move(r->begin(), r->end(), std::back_inserter(all));
        return all.empty() ? std::nullopt : Result(std::move(all));
    }
    size_t     i   = 0;
    auto const end = key.data() + key.size();
    if (auto [ptr, ec] = std::from_chars(key.data(), end, i); ec != std::errc{} || ptr != end || i >= n) return std::nullopt;
    return get(i, p.next());
}

Result colors(CompoundTag const* tag, std::string_view name, Path const& p) {
    auto const* list = child<ByteArrayTag>(tag, name);
    return each(p, list ? list->size() : 0, [&](size_t i, Path const&) -> Result {
        size_t const c = (*list)[i];
        return c < std::size(kFireworkColors) ? one(int64_t(kFireworkColors[c])) : std::nullopt;
    });
}
Result explosion(CompoundTag const* tag, Path const& p) {
    if (!tag) return std::nullopt;
    auto const key = p[0];
    if (key.empty()) return present(true);
    if (key == "shape") return one(at(kFireworkShapes, number(tag, "FireworkType").value_or(0)));
    if (key == "has_trail") return flag(number(tag, "FireworkTrail").value_or(0) != 0);
    if (key == "has_twinkle") return flag(number(tag, "FireworkFlicker").value_or(0) != 0);
    if (key == "colors") return colors(tag, "FireworkColor", p.next());
    if (key == "fade_colors") return colors(tag, "FireworkFade", p.next());
    return std::nullopt;
}
Result fireworks(CompoundTag const* data, Path const& p) {
    auto const* tag = child<CompoundTag>(data, "Fireworks");
    if (p.done()) return present(true);
    if (p[0] == "flight_duration") return one(number(tag, "Flight").value_or(1));
    if (p[0] != "explosions") return std::nullopt;
    auto const* list = child<ListTag>(tag, "Explosions");
    return each(p.next(), length(list), [&](size_t i, Path const& r) { return explosion(compound(*list, i), r); });
}

// A stack kept in another's data ({Name, Count, Damage}).
Result nested(std::string_view name, int aux, int64_t count, Path const& p) {
    if (name.empty()) return std::nullopt;
    if (p.done()) return present(true);
    if (p[0] == "id") return one(itemids::toJava(std::string(name), aux).value_or(std::string(bare(name))));
    if (p[0] == "count") return one(count);
    return std::nullopt;
}
Result nested(CompoundTag const* tag, Path const& p) {
    return nested(text(tag, "Name"), int(number(tag, "Damage").value_or(0)), number(tag, "Count").value_or(1), p);
}
// The filled slots of a list of stacks (a bundle's keeps its empty ones).
std::vector<CompoundTag const*> stacks(ListTag const* list) {
    std::vector<CompoundTag const*> out;
    for (size_t i = 0; i < length(list); ++i)
        if (auto const* t = compound(*list, i); !text(t, "Name").empty() && number(t, "Count").value_or(1) > 0) out.push_back(t);
    return out;
}

Result charged(ItemStackBase const& stack, Path const& p) {
    auto const*             tag    = child<CompoundTag>(stack.mUserData.get(), "chargedItem");
    std::string_view        name   = text(tag, "Name");
    int                     aux    = int(number(tag, "Damage").value_or(0));
    ItemInstance const*     loaded = stack.mChargedItem.get();
    if (name.empty() && loaded)
        if (Item const* item = loaded->mItem.get()) {
            name = item->mFullName->getString();
            aux  = loaded->mAuxValue;
        }
    if (name.empty()) return std::nullopt;
    // Java lists a multishot crossbow's three shots, Bedrock keeps the one.
    size_t n = 1;
    if (auto const* list = child<ListTag>(stack.mUserData.get(), "ench"))
        for (size_t i = 0; i < list->size(); ++i)
            if (number(compound(*list, i), "id") == kMultishot) n = 3;
    return each(p, n, [&](size_t, Path const& r) { return nested(name, aux, 1, r); });
}

Result enchantments(CompoundTag const* data, Path p) {
    auto const* list = child<ListTag>(data, "ench");
    if (!length(list)) return std::nullopt;
    if (p[0] == "levels") p = p.next();
    auto const key = p[0];
    if (key.empty()) return present(true);
    int const id = key == "*" ? -1 : enchantIndex(std::string(key));
    if (key != "*" && id < 0) return std::nullopt;
    Values out;
    for (size_t i = 0; i < list->size(); ++i) {
        auto const* e = compound(*list, i);
        if (e && (id < 0 || number(e, "id") == id)) out.push_back(std::to_string(number(e, "lvl").value_or(1)));
    }
    return out.empty() ? std::nullopt : Result(std::move(out));
}

Axolotl const* axolotl(CompoundTag const* data) {
    if (auto v = number(data, "Variant"); v && *v >= 0 && *v < int64_t(std::size(kAxolotls))) return &kAxolotls[*v];
    if (auto const color = text(data, "ColorID"); !color.empty())
        for (auto const& a : kAxolotls)
            if (a.colorId == color) return &a;
    return nullptr;
}
Result bucketEntity(std::string_view id, CompoundTag const* data, Path const& p) {
    if (!data) return std::nullopt;
    if (p.done()) return present(true);
    if (p[0] == "Variant") {
        if (id != "axolotl_bucket") return std::nullopt;
        auto const* a = axolotl(data);
        return a ? one(std::string(a->javaVariant)) : std::nullopt;
    }
    if (p[0] == "Age") {
        if (id != "axolotl_bucket" && id != "tadpole_bucket") return std::nullopt;
        if (auto age = number(data, "Age"); age && *age != 0) return one(*age);
        bool const baby = id == "axolotl_bucket"
                       && (number(data, "IsBaby").value_or(0) != 0 || text(data, "BodyID").find("Baby") != std::string_view::npos);
        return one(int64_t(baby ? -24000 : 0));
    }
    return std::nullopt;
}
Result tropicalFish(CompoundTag const* data, std::string_view part) {
    if (part == "tropical_fish/base_color") return one(at(kDyes, number(data, "Color").value_or(-1)));
    if (part == "tropical_fish/pattern_color") return one(at(kDyes, number(data, "Color2").value_or(-1)));
    if (part != "tropical_fish/pattern") return std::nullopt;
    auto const size = number(data, "Variant");
    if (!size || (*size != 0 && *size != 1)) return std::nullopt;
    return one(at(kFishPatterns[*size], number(data, "MarkVariant").value_or(0)));
}

Result pages(CompoundTag const* data, Path const& p) {
    auto const* list = child<ListTag>(data, "pages");
    return each(p, length(list), [&](size_t i, Path const& r) -> Result {
        if (!r.done() && r[0] != "raw") return std::nullopt;
        return one(std::string(text(compound(*list, i), "text")));
    });
}
Result writtenBook(CompoundTag const* data, Path const& p) {
    if (!data) return std::nullopt;
    if (p.done()) return present(true);
    if (p[0] == "pages") return pages(data, p.next());
    if (p[0] == "generation") return one(number(data, "generation").value_or(0));
    if (p[0] == "author" || (p[0] == "title" && (p[1].empty() || p[1] == "raw")))
        if (auto const* s = child<StringTag>(data, p[0])) return one(static_cast<std::string const&>(*s));
    return std::nullopt;
}

Result bannerPatterns(CompoundTag const* data, Path const& p) {
    auto const* list = child<ListTag>(data, "Patterns");
    return each(p, length(list), [&](size_t i, Path const& r) -> Result {
        auto const* t = compound(*list, i);
        if (r.done()) return present(t);
        if (r[0] == "color") return one(at(kDyes, 15 - number(t, "Color").value_or(-1)));
        if (r[0] != "pattern") return std::nullopt;
        char const* name = find(kBannerPatterns, text(t, "Pattern"));
        return name ? one(std::string(name)) : std::nullopt;
    });
}

Result blockState(ItemStackBase const& stack, std::string_view id, Path const& p) {
    std::optional<std::string> value;
    std::string_view           key;
    if (id.starts_with("light_block_")) {
        key   = "level";
        value = std::string(id.substr(12));
    } else if ((id == "beehive" || id == "bee_nest") && stack.mBlock) {
        key = "honey_level";
        CompoundTag const& block = *stack.mBlock->mSerializationId;
        if (auto n = number(child<CompoundTag>(&block, "states"), key)) value = std::to_string(*n);
    }
    if (!value) return std::nullopt;
    if (p.done()) return present(true);
    return p[0] == key ? one(std::move(value)) : std::nullopt;
}

Result look(ItemStackBase const& stack, Path const& path) {
    Item const* item = stack.mItem.get();
    if (!item || path.done()) return std::nullopt;
    std::string_view const id   = bare(item->mFullName->getString());
    CompoundTag const*     data = stack.mUserData.get();
    std::string_view const part = path[0];
    Path const             p    = path.next();

    if (part == "damage" || part == "max_damage") {
        int const max = item->getMaxDamage();
        if (max <= 0) return std::nullopt;
        return one(int64_t(part == "damage" ? stack.getDamageValue() : max));
    }
    if (part == "custom_name") {
        auto name = text(child<CompoundTag>(data, "display"), "Name");
        if (name.empty() && id.ends_with("_bucket")) name = text(data, "CustomName"); // a named fish
        return name.empty() ? std::nullopt : one(std::string(name));
    }
    if (part == "lore") {
        auto const* list = child<ListTag>(child<CompoundTag>(data, "display"), "Lore");
        return each(p, length(list), [&](size_t i, Path const&) -> Result {
            auto const* line = entry<StringTag>(*list, i, Tag::String);
            return line ? one(static_cast<std::string const&>(*line)) : std::nullopt;
        });
    }
    if (part == "enchantments") return id == "enchanted_book" ? std::nullopt : enchantments(data, p);
    if (part == "stored_enchantments") return id == "enchanted_book" ? enchantments(data, p) : std::nullopt;
    if (part == "repair_cost") return one(number(data, "RepairCost").value_or(0));
    if (part == "unbreakable") return present(number(data, "Unbreakable").value_or(0) != 0);
    if (part == "dyed_color") {
        auto const color = number(data, "customColor");
        if (!color || id == "firework_star") return std::nullopt; // the star's is its explosion's
        return p.done() || p[0] == "rgb" ? one(int64_t(*color & 0xFFFFFF)) : std::nullopt;
    }
    if (part == "trim") {
        auto const* tag = child<CompoundTag>(data, "Trim");
        if (!tag || p.done()) return present(tag);
        auto const name = p[0] == "material" ? text(tag, "Material") : p[0] == "pattern" ? text(tag, "Pattern") : "";
        return name.empty() ? std::nullopt : one(std::string(bare(name)));
    }
    if (part == "potion_contents") {
        std::optional<std::string> potion;
        if (id == "potion" || id == "splash_potion" || id == "lingering_potion") potion = javaPotion(stack.getAuxValue());
        else if (id == "arrow") potion = javaTippedArrowPotion(stack.getAuxValue());
        if (!potion) return std::nullopt;
        if (p.done()) return present(true);
        return p[0] == "potion" ? one(std::move(potion)) : std::nullopt;
    }
    if (part == "fireworks") return id == "firework_rocket" ? fireworks(data, p) : std::nullopt;
    if (part == "firework_explosion")
        return id == "firework_star" ? explosion(child<CompoundTag>(data, "FireworksItem"), p) : std::nullopt;
    if (part == "suspicious_stew_effects") {
        if (id != "suspicious_stew") return std::nullopt;
        auto effect = javaStewEffect(stack.getAuxValue());
        return each(p, effect ? 1 : 0, [&](size_t, Path const& r) -> Result {
            if (r.done()) return present(true);
            return r[0] == "id" ? one(effect) : std::nullopt;
        });
    }
    if (part == "instrument") return id == "goat_horn" && p.done() ? one(javaInstrument(stack.getAuxValue())) : std::nullopt;
    if (part == "ominous_bottle_amplifier")
        return id == "ominous_bottle" && p.done() ? one(int64_t(stack.getAuxValue())) : std::nullopt;
    if (part == "bucket_entity_data") return id.ends_with("_bucket") ? bucketEntity(id, data, p) : std::nullopt;
    if (part == "axolotl/variant") {
        auto const* a = id == "axolotl_bucket" ? axolotl(data) : nullptr;
        return a ? one(std::string(a->name)) : std::nullopt;
    }
    if (part.starts_with("tropical_fish/")) return id == "tropical_fish_bucket" ? tropicalFish(data, part) : std::nullopt;
    if (part == "map_id") { // Bedrock's own number: good for "has one", never equal to a Java map's
        auto const map = number(data, "map_uuid");
        return map ? one(*map) : std::nullopt;
    }
    if (part == "charged_projectiles") return charged(stack, p);
    if (part == "bundle_contents" || part == "container") {
        bool const bundle = part == "bundle_contents";
        if (bundle != id.ends_with("bundle")) return std::nullopt;
        auto const list = stacks(child<ListTag>(data, bundle ? "storage_item_component_content" : "Items"));
        // A bundle whose contents were not sent still tells its weight.
        if (bundle && list.empty() && p.done()) return present(number(data, "bundle_weight").value_or(0) > 0);
        return each(p, list.size(), [&](size_t i, Path const& r) -> Result {
            if (r[0] == "slot" && !bundle) return one(number(list[i], "Slot").value_or(0));
            return nested(list[i], r[0] == "item" ? r.next() : r);
        });
    }
    if (part == "bees") {
        auto const* list = child<ListTag>(data, "Occupants");
        return each(p, length(list), [&](size_t, Path const& r) -> Result {
            if (r.done() || (r[0] == "entity_data" && r[1].empty())) return present(true);
            return r[0] == "entity_data" && r[1] == "id" ? one(std::string("bee")) : std::nullopt;
        });
    }
    if (part == "block_state") return blockState(stack, id, p);
    if (part == "banner_patterns") return bannerPatterns(data, p);
    if (part == "base_color") {
        auto const base = id == "shield" && p.done() ? number(data, "Base") : std::nullopt;
        return base ? one(at(kDyes, 15 - *base)) : std::nullopt;
    }
    if (part == "written_book_content") return id == "written_book" ? writtenBook(data, p) : std::nullopt;
    if (part == "writable_book_content") {
        if (id != "writable_book" || !length(child<ListTag>(data, "pages"))) return std::nullopt;
        if (p.done()) return present(true);
        return p[0] == "pages" ? pages(data, p.next()) : std::nullopt;
    }
    return std::nullopt; // custom_model_data, item_model...: Bedrock has no such thing
}

} // namespace

std::optional<std::vector<std::string>> component(ItemStackBase const& stack, std::string const& path) {
    try {
        return look(stack, Path(path));
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<std::string> javaPotion(int aux) { return at(kPotions, aux); }
std::optional<std::string> javaTippedArrowPotion(int aux) { return at(kPotions, int64_t(aux) - 1); }
std::optional<std::string> javaStewEffect(int aux) { return at(kStewEffects, aux); }
std::optional<std::string> javaInstrument(int aux) { return at(kInstruments, aux); }

int enchantIndex(std::string const& javaId) {
    for (int i = 0; i < int(std::size(kEnchants)); ++i)
        if (javaId == kEnchants[i]) return i;
    return -1;
}

} // namespace tessera::game::itemfacts
