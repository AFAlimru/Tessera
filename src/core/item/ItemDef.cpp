#include "core/item/ItemDef.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <format>
#include <set>

namespace tessera::itemdef {
namespace {

using json = nlohmann::json;

std::string stripNs(std::string s) {
    if (s.starts_with("minecraft:")) s = s.substr(10);
    return s;
}

// Java effect colours of the potions (water and the effect-less ones share water's).
struct PotionColor {
    char const* id;
    uint32_t    rgb;
};
constexpr uint32_t    kWaterColor    = 0x385DC6;
constexpr PotionColor kPotionColors[] = {
    {"water", kWaterColor},       {"mundane", kWaterColor},       {"thick", kWaterColor},        {"awkward", kWaterColor},
    {"night_vision", 0xC2FF66},   {"invisibility", 0xF6F6F6},     {"leaping", 0xFDFF84},         {"fire_resistance", 0xFF9900},
    {"swiftness", 0x33EBFF},      {"slowness", 0x8BAFE0},         {"water_breathing", 0x98DAC0}, {"healing", 0xF82423},
    {"harming", 0xA9656A},        {"poison", 0x87A363},           {"regeneration", 0xCD5CAB},    {"strength", 0xFFC700},
    {"weakness", 0x484D48},       {"wither", 0x736156},           {"turtle_master", 0x8D82E6},   {"slow_falling", 0xF3CFB9},
    {"luck", 0x59C106},           {"wind_charged", 0xBDC9FF},     {"weaving", 0x78695A},         {"oozing", 0x99FFA3},
    {"infested", 0x8C9B8C},
};

// The colours a "dye" or "firework" tint is drawn in ahead of time; a mixed one takes the nearest.
// White, orange, magenta, light blue, yellow, lime, pink, gray, light gray, cyan, purple, blue,
// brown, green, red, black.
constexpr uint32_t kDyeColors[] = {
    0xF9FFFE, 0xF9801D, 0xC74EBD, 0x3AB3DA, 0xFED83D, 0x80C71F, 0xF38BAA, 0x474F52,
    0x9D9D97, 0x169C9C, 0x8932B8, 0x3C44AA, 0x835432, 0x5E7C16, 0xB02E26, 0x1D1D21,
};
constexpr uint32_t kFireworkColors[] = {
    0xF0F0F0, 0xEB8844, 0xC354CD, 0x6689D3, 0xDECF2A, 0x41CD34, 0xD88198, 0x434343,
    0xABABAB, 0x287697, 0x7B2FBE, 0x253192, 0x51301A, 0x3B511A, 0xB3312C, 0x1E1B1B,
};

template <size_t N>
uint32_t nearest(uint32_t const (&palette)[N], uint32_t rgb) {
    uint32_t best = palette[0];
    int      off  = INT_MAX;
    for (uint32_t const p : palette) {
        int d = 0;
        for (int sh : {0, 8, 16}) {
            int const e = int((p >> sh) & 0xFF) - int((rgb >> sh) & 0xFF);
            d += e * e;
        }
        if (d < off) off = d, best = p;
    }
    return best;
}

uint32_t parseColor(json const& v, uint32_t fallback) {
    if (v.is_number_integer()) return uint32_t(v.get<int64_t>()) & 0xFFFFFFu;
    if (v.is_array() && v.size() >= 3) {
        auto ch = [&](size_t i) { return uint32_t(std::clamp(v[i].get<double>(), 0.0, 1.0) * 255.0 + 0.5); };
        return (ch(0) << 16) | (ch(1) << 8) | ch(2);
    }
    return fallback;
}

// A select case's "when" for a component, as comparable words.
void whenWords(json const& v, std::vector<std::string>& out) {
    if (v.is_string()) out.push_back(stripNs(v.get<std::string>()));
    else if (v.is_array()) {
        for (auto const& e : v) whenWords(e, out);
    } else if (v.is_object() && v.contains("potion") && v["potion"].is_string())
        out.push_back("potion:" + stripNs(v["potion"].get<std::string>()));
    else if (v.is_object() && v.contains("flight_duration") && (!v.contains("explosions") || v["explosions"].empty()))
        out.push_back("flight:" + v["flight_duration"].dump()); // a rocket without a star
    else if (v.is_object() && v.contains("id") && v["id"].is_string()) out.push_back("stew:" + stripNs(v["id"].get<std::string>()));
    else out.push_back(v.dump());
}

// A number, or {"min": a, "max": b}.
void minMax(json const& j, char const* key, int& lo, int& hi) {
    auto v = j.find(key);
    if (v == j.end()) return;
    if (v->is_number()) lo = hi = v->get<int>();
    else if (v->is_object()) lo = v->value("min", lo), hi = v->value("max", hi);
}

FireworksTest fireworksTest(json const& v) {
    FireworksTest t;
    minMax(v, "flight_duration", t.flightMin, t.flightMax);
    auto ex = v.find("explosions");
    if (ex == v.end() || !ex->is_object()) return t;
    minMax(*ex, "size", t.sizeMin, t.sizeMax);
    if (auto list = ex->find("contains"); list != ex->end() && list->is_array())
        for (auto const& e : *list) {
            if (!e.is_object()) continue;
            FireworksTest::Explosion one;
            one.shape = stripNs(e.value("shape", std::string{}));
            if (e.contains("has_twinkle")) one.twinkle = e.value("has_twinkle", false);
            if (e.contains("has_trail")) one.trail = e.value("has_trail", false);
            t.contains.push_back(std::move(one));
        }
    return t;
}

NodePtr parseNode(json const& j, std::vector<std::string>& warnings, int depth = 0) {
    auto n = std::make_shared<Node>();
    if (depth > 1024 || !j.is_object()) return n;
    std::string const type = stripNs(j.value("type", std::string{}));
    auto child = [&](char const* key) -> NodePtr {
        auto it = j.find(key);
        return it == j.end() ? nullptr : parseNode(*it, warnings, depth + 1);
    };
    if (type == "model") {
        n->kind  = Node::Kind::Model;
        n->model = j.value("model", std::string{});
        if (auto it = j.find("tints"); it != j.end() && it->is_array())
            for (auto const& t : *it) {
                Tint tint;
                if (t.is_object()) {
                    tint.type = stripNs(t.value("type", std::string{}));
                    if (tint.type == "grass") tint.color = 0x7CBD6B;          // Java's inventory grass
                    else if (tint.type == "potion") tint.color = kWaterColor; // Java: no contents
                    if (auto v = t.find("value"); v != t.end()) tint.color = parseColor(*v, tint.color);
                    if (auto v = t.find("default"); v != t.end()) tint.color = parseColor(*v, tint.color);
                }
                n->tints.push_back(std::move(tint));
            }
    } else if (type == "composite") {
        n->kind = Node::Kind::Composite;
        if (auto it = j.find("models"); it != j.end() && it->is_array())
            for (auto const& m : *it) n->children.push_back(parseNode(m, warnings, depth + 1));
    } else if (type == "condition") {
        n->kind      = Node::Kind::Condition;
        n->property  = stripNs(j.value("property", std::string{}));
        n->component = stripNs(j.value("component", std::string{}));
        n->onTrue    = child("on_true");
        n->onFalse   = child("on_false");
        n->predicate = stripNs(j.value("predicate", std::string{}));
        n->ignoreDefault = j.value("ignore_default", false);
        if (auto v = j.find("value"); v != j.end() && v->is_object() && n->predicate == "fireworks") n->fireworks = fireworksTest(*v);
        if (auto v = j.find("value"); v != j.end() && v->is_array() && (n->predicate == "enchantments" || n->predicate == "stored_enchantments"))
            for (auto const& e : *v) {
                EnchantTest test;
                if (!e.is_object()) continue;
                if (auto ids = e.find("enchantments"); ids != e.end()) {
                    if (ids->is_string()) test.ids.push_back(stripNs(ids->get<std::string>()));
                    else if (ids->is_array())
                        for (auto const& id : *ids)
                            if (id.is_string()) test.ids.push_back(stripNs(id.get<std::string>()));
                }
                if (auto lv = e.find("levels"); lv != e.end()) {
                    if (lv->is_number()) test.min = test.max = lv->get<int>();
                    else if (lv->is_object()) test.min = lv->value("min", 1), test.max = lv->value("max", 255);
                }
                n->enchantTests.push_back(std::move(test));
            }
    } else if (type == "select") {
        n->kind      = Node::Kind::Select;
        n->property  = stripNs(j.value("property", std::string{}));
        n->component = stripNs(j.value("component", std::string{}));
        n->blockState = j.value("block_state_property", std::string{});
        n->fallback  = child("fallback");
        if (auto it = j.find("cases"); it != j.end() && it->is_array())
            for (auto const& c : *it) {
                std::vector<std::string> when;
                if (auto w = c.find("when"); w != c.end()) whenWords(*w, when);
                n->cases.push_back({std::move(when), c.contains("model") ? parseNode(c["model"], warnings, depth + 1) : nullptr});
            }
    } else if (type == "range_dispatch") {
        n->kind      = Node::Kind::Range;
        n->property  = stripNs(j.value("property", std::string{}));
        n->scale     = j.value("scale", 1.f);
        n->normalize = j.value("normalize", true);
        n->remaining = j.value("remaining", false);
        n->fallback  = child("fallback");
        if (auto it = j.find("entries"); it != j.end() && it->is_array())
            for (auto const& e : *it)
                if (e.contains("model")) n->entries.push_back({e.value("threshold", 0.f), parseNode(e["model"], warnings, depth + 1)});
        std::stable_sort(n->entries.begin(), n->entries.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
    } else if (type == "empty") {
        n->kind = Node::Kind::Empty;
    } else {
        n->kind = Node::Kind::Unsupported; // special (chests, heads, shields...), bundle/selected_item
        warnings.push_back("model type \"" + type + "\" is not supported (the game's icon stays)");
    }
    return n;
}

bool conditionKnown(Node const& n) {
    auto const& p = n.property;
    if (p == "damaged" || p == "broken" || p == "using_item" || p == "fishing_rod/cast") return true;
    if (p == "has_component") {
        for (char const* c : {"custom_name", "enchantments", "stored_enchantments", "damage", "dyed_color", "trim", "charged_projectiles",
                              "bundle_contents", "unbreakable", "lore", "map_id"})
            if (n.component == c) return true;
        return false;
    }
    return p == "component" && !n.enchantTests.empty(); // (fireworks: see outcomes)
}

bool selectKnown(Node const& n) {
    auto const& p = n.property;
    if (p == "display_context" || p == "main_hand" || p == "charge_type" || p == "block_state") return true;
    if (p != "component") return false; // (fireworks: see outcomes)
    for (char const* c : {"custom_name", "potion_contents", "suspicious_stew_effects", "instrument", "ominous_bottle_amplifier", "axolotl/variant",
                          "tropical_fish/pattern", "tropical_fish/base_color", "tropical_fish/pattern_color", "base_color", "dyed_color"})
        if (n.component == c) return true;
    return false;
}

// The needle of a compass, the hour of a clock.
bool isLive(Node const& n) { return n.kind == Node::Kind::Range && (n.property == "compass" || n.property == "time"); }

// How far a bow or crossbow is drawn.
bool isDrawn(Node const& n) { return n.kind == Node::Kind::Range && (n.property == "use_duration" || n.property == "crossbow/pull"); }

// Whether a tint takes a colour of the stack's.
bool ofStack(std::string const& type) { return type == "potion" || type == "dye" || type == "firework"; }

// The model with its tint colours; tints of the stack's own colour take `own` when given.
std::string specOf(Node const& n, uint32_t const* own) {
    std::string spec = n.model;
    for (size_t i = 0; i < n.tints.size(); ++i) {
        uint32_t const c = ofStack(n.tints[i].type) && own ? *own : n.tints[i].color;
        spec += std::format("{}{:06x}", i ? "," : "~", c & 0xFFFFFFu);
    }
    return spec;
}

void collect(NodePtr const& n, std::set<ModelSet>& out) {
    if (!n) return;
    switch (n->kind) {
    case Node::Kind::Model: {
        out.insert({specOf(*n, nullptr)}); // the default colours
        for (auto const& t : n->tints) {
            if (t.type == "potion")
                for (auto const& p : kPotionColors) out.insert({specOf(*n, &p.rgb)});
            else if (t.type == "dye")
                for (uint32_t const& c : kDyeColors) out.insert({specOf(*n, &c)});
            else if (t.type == "firework")
                for (uint32_t const& c : kFireworkColors) out.insert({specOf(*n, &c)});
        }
        break;
    }
    case Node::Kind::Empty: out.insert(ModelSet{}); break; // (insert({}) would insert nothing)
    case Node::Kind::Composite: {
        std::set<ModelSet> acc{{}};
        for (auto const& c : n->children) {
            std::set<ModelSet> part;
            collect(c, part);
            if (part.empty()) return; // an unsupported child: the composite cannot be drawn
            std::set<ModelSet> next;
            for (auto const& a : acc)
                for (auto const& b : part) {
                    ModelSet m = a;
                    m.insert(m.end(), b.begin(), b.end());
                    next.insert(std::move(m));
                }
            acc.swap(next);
            if (acc.size() > 64) return; // keep it small
        }
        out.insert(acc.begin(), acc.end());
        break;
    }
    // Choices Tessera cannot evaluate always come out one way (see condition / selectValue /
    // rangeValue): only that branch is listed, so no icons are drawn that are never shown.
    case Node::Kind::Condition:
        if (conditionKnown(*n)) collect(n->onTrue, out);
        collect(n->onFalse, out);
        break;
    case Node::Kind::Select:
        if (selectKnown(*n))
            for (auto const& [w, m] : n->cases) collect(m, out);
        collect(n->fallback, out);
        break;
    case Node::Kind::Range:
        if (isLive(*n) || isDrawn(*n) || n->property == "count" || n->property == "damage") {
            for (auto const& [t, m] : n->entries) collect(m, out);
            collect(n->fallback, out);
        } else {
            NodePtr best = nullptr;
            for (auto const& [t, m] : n->entries)
                if (t <= 0.f) best = m;
            collect(best ? best : n->fallback, out);
        }
        break;
    case Node::Kind::Unsupported: break;
    }
}

// A component value of the stack; nullopt when it has none.
std::optional<std::vector<std::string>> values(Context const& ctx, std::string const& path) {
    return ctx.facts->component ? ctx.facts->component(path) : std::nullopt;
}
std::optional<std::string> value(Context const& ctx, std::string const& path) {
    auto v = values(ctx, path);
    return v && !v->empty() ? std::optional(v->front()) : std::nullopt;
}
int number(Context const& ctx, std::string const& path, int fallback) {
    auto const v = value(ctx, path);
    return v ? std::atoi(v->c_str()) : fallback;
}

bool fireworks(FireworksTest const& t, Context const& ctx) {
    int const flight = number(ctx, "fireworks.flight_duration", -1), size = number(ctx, "fireworks.explosions.count", 0);
    if (flight < t.flightMin || flight > t.flightMax || size < t.sizeMin || size > t.sizeMax) return false;
    for (auto const& want : t.contains) {
        bool found = false;
        for (int i = 0; i < size && !found; ++i) {
            std::string const at = std::format("fireworks.explosions.{}.", i);
            found = (want.shape.empty() || value(ctx, at + "shape") == want.shape)
                 && (!want.twinkle || (value(ctx, at + "has_twinkle") == "true") == *want.twinkle)
                 && (!want.trail || (value(ctx, at + "has_trail") == "true") == *want.trail);
        }
        if (!found) return false;
    }
    return true;
}

bool condition(Node const& n, Context const& ctx) {
    auto const& f = *ctx.facts;
    auto const& p = n.property;
    if (p == "damaged") return f.maxDamage > 0 && f.damage > 0;
    if (p == "broken") return f.maxDamage > 0 && f.damage >= f.maxDamage - 1;
    if (p == "using_item") return ctx.drawn.has_value();
    if (p == "fishing_rod/cast") return ctx.cast;
    if (p == "has_component") {
        auto const& c = n.component;
        if (c == "custom_name") return f.name.has_value();
        // Every item has the component "enchantments", every tool "damage" (empty, 0) in Java.
        if (c == "enchantments") return !n.ignoreDefault || ctx.anyEnchantment;
        if (c == "stored_enchantments") return ctx.anyEnchantment;
        if (c == "damage") return n.ignoreDefault ? f.damage > 0 : f.maxDamage > 0;
        return conditionKnown(n) && values(ctx, c).has_value();
    }
    if (p == "component" && n.fireworks) return fireworks(*n.fireworks, ctx);
    if (p == "component" && !n.enchantTests.empty()) {
        for (auto const& test : n.enchantTests) {
            bool ok = false;
            if (test.ids.empty()) ok = ctx.anyEnchantment;
            else if (f.enchantLevel)
                for (auto const& id : test.ids) {
                    int const level = f.enchantLevel(id);
                    if (level >= std::max(1, test.min) && level <= test.max) ok = true;
                }
            if (!ok) return false;
        }
        return true;
    }
    return false; // selected, carried, keybind_down, custom_model_data, ...
}

std::optional<std::string> selectValue(Node const& n, Context const& ctx) {
    auto const& p = n.property;
    if (p == "display_context") return ctx.displayContext;
    if (p == "main_hand") return std::string("right");
    if (p == "component" && n.component == "custom_name" && ctx.facts->name) return *ctx.facts->name;
    if (p == "component" && n.component == "potion_contents" && ctx.facts->potion)
        if (auto id = ctx.facts->potion()) return "potion:" + *id;
    if (p == "component" && n.component == "suspicious_stew_effects" && ctx.facts->stewEffect) return "stew:" + *ctx.facts->stewEffect;
    if (p == "component" && n.component == "fireworks") {
        auto const flight = value(ctx, "fireworks.flight_duration");
        return flight && number(ctx, "fireworks.explosions.count", 0) == 0 ? std::optional("flight:" + *flight) : std::nullopt;
    }
    if (p == "component" && selectKnown(n)) return value(ctx, n.component);
    if (p == "charge_type") {
        auto const shot = value(ctx, "charged_projectiles.0.id");
        return std::string(!shot ? "none" : *shot == "firework_rocket" ? "rocket" : "arrow");
    }
    if (p == "block_state") return value(ctx, "block_state." + n.blockState);
    return std::nullopt; // local_time, context_dimension, ...
}

float rangeValue(Node const& n, Context const& ctx) {
    auto const& f = *ctx.facts;
    auto const& p = n.property;
    if (p == "count") return n.normalize ? float(f.count) / float(std::max(1, ctx.maxStack)) : float(f.count);
    if (p == "damage") {
        if (f.maxDamage <= 0) return 0.f;
        return n.normalize ? float(f.damage) / float(f.maxDamage) : float(f.damage);
    }
    if (isLive(n) && ctx.live) return *ctx.live;
    if (p == "crossbow/pull") return ctx.drawn.value_or(0.f);
    if (p == "use_duration" && ctx.drawn) return n.remaining ? 72000.f - *ctx.drawn * 20.f : *ctx.drawn * 20.f; // ticks; a bow's
    return 0.f; // custom_model_data, cooldown, ...
}

std::optional<ModelSet> eval(NodePtr const& n, Context const& ctx, int depth = 0) {
    if (!n || depth > 1024) return std::nullopt;
    switch (n->kind) {
    case Node::Kind::Model: {
        std::optional<uint32_t> own;
        for (auto const& t : n->tints)
            if (t.type == "potion" && ctx.facts->potion) {
                if (auto id = ctx.facts->potion()) own = potionColor(*id);
            } else if (t.type == "dye") {
                if (auto rgb = value(ctx, "dyed_color")) own = nearest(kDyeColors, uint32_t(std::strtoul(rgb->c_str(), nullptr, 10)));
            } else if (t.type == "firework") {
                if (auto colors = values(ctx, "firework_explosion.colors.*"); colors && !colors->empty()) { // Java: their mean
                    uint32_t sum[3]{};
                    for (auto const& c : *colors)
                        for (int k = 0; k < 3; ++k) sum[k] += (uint32_t(std::strtoul(c.c_str(), nullptr, 10)) >> (8 * k)) & 0xFF;
                    uint32_t const n3 = uint32_t(colors->size());
                    own = nearest(kFireworkColors, (sum[0] / n3) | ((sum[1] / n3) << 8) | ((sum[2] / n3) << 16));
                }
            }
        return ModelSet{specOf(*n, own ? &*own : nullptr)};
    }
    case Node::Kind::Empty: return ModelSet{};
    case Node::Kind::Composite: {
        ModelSet out;
        for (auto const& c : n->children) {
            auto part = eval(c, ctx, depth + 1);
            if (!part) return std::nullopt;
            out.insert(out.end(), part->begin(), part->end());
        }
        return out;
    }
    case Node::Kind::Condition: return eval(condition(*n, ctx) ? n->onTrue : n->onFalse, ctx, depth + 1);
    case Node::Kind::Select: {
        // A trimmed armour piece: Java paints the trim from palettes, the game's own icon has it.
        if (n->property == "trim_material" && value(ctx, "trim.material")) return std::nullopt;
        if (auto v = selectValue(*n, ctx))
            for (auto const& [when, m] : n->cases)
                if (std::find(when.begin(), when.end(), *v) != when.end()) return eval(m, ctx, depth + 1);
        return eval(n->fallback, ctx, depth + 1);
    }
    case Node::Kind::Range: {
        if (isLive(*n) && !ctx.live) return std::nullopt; // the game's own icon turns
        float const v    = rangeValue(*n, ctx) * n->scale;
        NodePtr     best = nullptr;
        for (auto const& [t, m] : n->entries)
            if (t <= v) best = m;
        return eval(best ? best : n->fallback, ctx, depth + 1);
    }
    case Node::Kind::Unsupported: return std::nullopt;
    }
    return std::nullopt;
}

template <class F>
bool anyNode(NodePtr const& n, F const& test) {
    if (!n) return false;
    if (test(*n) || anyNode(n->onTrue, test) || anyNode(n->onFalse, test) || anyNode(n->fallback, test)) return true;
    for (auto const& c : n->children)
        if (anyNode(c, test)) return true;
    for (auto const& [w, m] : n->cases)
        if (anyNode(m, test)) return true;
    for (auto const& [t, m] : n->entries)
        if (anyNode(m, test)) return true;
    return false;
}

// What a definition gives for the rockets there are: flight 1 to 3, without a star, with one of each
// kind, with several. (Packs list these side by side in a composite: every combination of its
// branches would be far too many.)
void collectRockets(NodePtr const& root, std::set<ModelSet>& out) {
    struct Star {
        char const* shape;
        bool        twinkle, trail;
    };
    std::vector<std::vector<Star>> loads{{}};
    for (char const* shape : {"small_ball", "large_ball", "star", "creeper", "burst"})
        for (int k = 0; k < 4; ++k) {
            loads.push_back({{shape, (k & 1) != 0, (k & 2) != 0}});
            loads.push_back({2, loads.back().front()});
        }
    cit::Facts f;
    f.id = "firework_rocket";
    for (int flight = 1; flight <= 3; ++flight)
        for (auto const& stars : loads) {
            f.component = [&](std::string const& path) -> std::optional<std::vector<std::string>> {
                if (path == "fireworks.flight_duration") return std::vector{std::to_string(flight)};
                if (path == "fireworks.explosions.count") return std::vector{std::to_string(stars.size())};
                if (stars.empty() || !path.starts_with("fireworks.explosions.")) return std::nullopt;
                if (path.ends_with(".shape")) return std::vector<std::string>{stars[0].shape};
                bool const on = path.ends_with(".has_twinkle") ? stars[0].twinkle : stars[0].trail;
                return std::vector<std::string>{on ? "true" : "false"};
            };
            Context ctx;
            ctx.facts = &f;
            if (auto set = eval(root, ctx)) out.insert(std::move(*set));
        }
}

} // namespace

ModelSpec splitSpec(std::string const& spec) {
    ModelSpec out;
    auto const at = spec.find('~');
    out.model     = spec.substr(0, at);
    if (at == std::string::npos) return out;
    for (size_t i = at + 1; i < spec.size();) {
        size_t const end = std::min(spec.find(',', i), spec.size());
        out.tints.push_back(uint32_t(std::strtoul(spec.substr(i, end - i).c_str(), nullptr, 16)));
        i = end + 1;
    }
    return out;
}

std::optional<uint32_t> potionColor(std::string const& javaPotion) {
    std::string id = stripNs(javaPotion);
    for (char const* prefix : {"long_", "strong_"})
        if (id.starts_with(prefix)) id = id.substr(std::strlen(prefix));
    for (auto const& p : kPotionColors)
        if (id == p.id) return p.rgb;
    return std::nullopt;
}

std::optional<Definition> parse(std::string const& path, std::string const& text, std::string& error) {
    json j = json::parse(text, nullptr, false, true);
    if (j.is_discarded() || !j.is_object()) {
        error = "not valid JSON";
        return std::nullopt;
    }
    auto it = j.find("model");
    if (it == j.end()) {
        error = "no \"model\"";
        return std::nullopt;
    }
    Definition d;
    d.file = path;
    std::string name = path;
    if (auto slash = name.find_last_of('/'); slash != std::string::npos) name = name.substr(slash + 1);
    if (name.ends_with(".json")) name.resize(name.size() - 5);
    d.item = name;
    d.root = parseNode(*it, d.warnings);
    return d;
}

std::vector<ModelSet> outcomes(Definition const& def) {
    std::set<ModelSet> out;
    collect(def.root, out);
    if (anyNode(def.root, [](Node const& n) { return n.fireworks || (n.kind == Node::Kind::Select && n.component == "fireworks"); }))
        collectRockets(def.root, out);
    return {out.begin(), out.end()};
}

std::optional<ModelSet> pick(Definition const& def, Context const& ctx) {
    if (!ctx.facts) return std::nullopt;
    return eval(def.root, ctx);
}

} // namespace tessera::itemdef
