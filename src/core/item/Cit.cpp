#include "core/item/Cit.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <climits>
#include <cstdlib>
#include <cwctype>
#include <map>
#include <regex>
#include <span>
#include <string_view>

namespace tessera::cit {

struct ValueMatch::Compiled {
    std::wregex re;
};

namespace {

using Values = std::optional<std::vector<std::string>>;

bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\f' || c == '\r' || c == '\n'; }

// Lists are separated by spaces; OptiFine also takes commas between numbers.
std::vector<std::string> words(std::string const& s) {
    std::vector<std::string> out;
    std::string              cur;
    for (char c : s) {
        if (isBlank(c) || c == ',') {
            if (!cur.empty()) out.push_back(std::move(cur)), cur.clear();
        } else cur += c;
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

std::vector<std::string> segments(std::string const& path) {
    std::vector<std::string> out;
    size_t                   start = 0;
    while (true) {
        auto const dot = path.find('.', start);
        out.push_back(path.substr(start, dot == std::string::npos ? dot : dot - start));
        if (dot == std::string::npos) return out;
        start = dot + 1;
    }
}

// Other namespaces stay: "mod:sword" is not "sword".
std::string stripMc(std::string s) {
    if (s.starts_with("minecraft:")) s.erase(0, 10);
    return s;
}

std::optional<long> toLong(std::string_view s) {
    if (s.starts_with('+')) s.remove_prefix(1);
    long v = 0;
    auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

// ---- text ----

void appendUtf8(std::string& out, uint32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | c >> 6), out += char(0x80 | (c & 0x3F));
    else if (c < 0x10000) out += char(0xE0 | c >> 12), out += char(0x80 | (c >> 6 & 0x3F)), out += char(0x80 | (c & 0x3F));
    else
        out += char(0xF0 | c >> 18), out += char(0x80 | (c >> 12 & 0x3F)), out += char(0x80 | (c >> 6 & 0x3F)),
            out += char(0x80 | (c & 0x3F));
}

// The code point at i, moving i past it; nullopt (i unmoved) for bytes that are not UTF-8.
std::optional<uint32_t> nextUtf8(std::string_view s, size_t& i) {
    uint8_t const b = uint8_t(s[i]);
    int const     n = b < 0x80 ? 0 : (b & 0xE0) == 0xC0 ? 1 : (b & 0xF0) == 0xE0 ? 2 : (b & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0 || i + size_t(n) >= s.size() + (n == 0)) return std::nullopt;
    uint32_t c = n == 0 ? b : b & (0x3F >> n);
    for (int k = 1; k <= n; ++k) {
        uint8_t const next = uint8_t(s[i + size_t(k)]);
        if ((next & 0xC0) != 0x80) return std::nullopt;
        c = c << 6 | (next & 0x3F);
    }
    i += size_t(n) + 1;
    return c;
}

// Characters, not bytes, so "?" and "." take one letter of any language.
std::wstring wide(std::string_view s) {
    std::wstring out;
    for (size_t i = 0; i < s.size();) {
        auto const     cp = nextUtf8(s, i);
        uint32_t const c  = cp ? *cp : uint8_t(s[i++]);
        if (sizeof(wchar_t) == 2 && c > 0xFFFF) {
            out += wchar_t(0xD800 + ((c - 0x10000) >> 10));
            out += wchar_t(0xDC00 + ((c - 0x10000) & 0x3FF));
        } else out += wchar_t(c);
    }
    return out;
}

std::wstring lower(std::wstring s) {
    for (auto& c : s) c = wchar_t(std::towlower(wint_t(c)));
    return s;
}

// "*" = anything, "?" = one character, "\" takes the next one as it is.
bool wildcard(std::wstring const& pat, std::wstring const& s) {
    size_t p = 0, v = 0, star = std::wstring::npos, mark = 0;
    while (v < s.size()) {
        if (p < pat.size() && pat[p] == L'*') {
            star = p++;
            mark = v;
            continue;
        }
        if (p < pat.size()) {
            bool const escaped = pat[p] == L'\\' && p + 1 < pat.size();
            if ((!escaped && pat[p] == L'?') || pat[p + escaped] == s[v]) {
                p += 1 + size_t(escaped);
                ++v;
                continue;
            }
        }
        if (star == std::wstring::npos) return false;
        p = star + 1;
        v = ++mark;
    }
    while (p < pat.size() && pat[p] == L'*') ++p;
    return p == pat.size();
}

// ---- .properties files ----

} // namespace

// \n \t \\ \: \= \u00a7 ... as java.util.Properties reads them.
std::string unescape(std::string_view s) {
    auto const unit = [&](size_t at) -> std::optional<uint32_t> { // the XXXX of \uXXXX at the backslash
        if (at + 6 > s.size() || s[at] != '\\' || s[at + 1] != 'u') return std::nullopt;
        uint32_t v = 0;
        auto     r = std::from_chars(s.data() + at + 2, s.data() + at + 6, v, 16);
        if (r.ec != std::errc{} || r.ptr != s.data() + at + 6) return std::nullopt;
        return v;
    };
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            out += s[i];
            continue;
        }
        if (auto c = unit(i)) {
            i += 5;
            if (*c >= 0xD800 && *c < 0xDC00)
                if (auto low = unit(i + 1); low && *low >= 0xDC00 && *low < 0xE000) {
                    c = 0x10000 + ((*c - 0xD800) << 10) + (*low - 0xDC00);
                    i += 6;
                }
            appendUtf8(out, *c);
            continue;
        }
        if (++i >= s.size()) break;
        switch (s[i]) {
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'f': out += '\f'; break;
        default: out += s[i];
        }
    }
    return out;
}

namespace {

std::map<std::string, std::string> properties(std::string text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    bool utf8 = true;
    for (size_t i = 0; i < text.size() && utf8;) utf8 = nextUtf8(text, i).has_value();
    if (!utf8) { // Java's own encoding for these files is Latin-1
        std::string converted;
        for (char c : text) appendUtf8(converted, uint8_t(c));
        text = std::move(converted);
    }

    std::map<std::string, std::string> kv;
    size_t                             i   = 0;
    auto const                         eol = [&] { return text[i] == '\n' || text[i] == '\r'; };
    while (i < text.size()) {
        while (i < text.size() && isBlank(text[i])) ++i;
        if (i >= text.size()) break;
        if (text[i] == '#' || text[i] == '!') {
            while (i < text.size() && !eol()) ++i;
            continue;
        }
        // One line with its continuations: "\" at the end drops the break and the next indent.
        std::string line;
        for (; i < text.size() && !eol(); ++i) {
            if (text[i] != '\\') {
                line += text[i];
                continue;
            }
            if (++i >= text.size()) break;
            if (!eol()) {
                line += '\\', line += text[i];
                continue;
            }
            if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            while (i + 1 < text.size() && (text[i + 1] == ' ' || text[i + 1] == '\t' || text[i + 1] == '\f')) ++i;
        }
        // "=" first, so that "components.minecraft:lore=x" works without its "\" too.
        auto const separator = [&](auto const& is) {
            for (size_t k = 0; k < line.size(); ++k) {
                if (line[k] == '\\') ++k;
                else if (is(line[k])) return k;
            }
            return std::string::npos;
        };
        size_t cut = separator([](char c) { return c == '='; });
        if (cut == std::string::npos) cut = separator([](char c) { return c == ':'; });
        if (cut == std::string::npos) cut = separator(isBlank);
        if (cut == std::string::npos) cut = line.size();
        std::string_view key = std::string_view(line).substr(0, cut), value = std::string_view(line).substr(std::min(cut + 1, line.size()));
        auto const       trimEnd = [](std::string_view& s) {
            while (!s.empty() && isBlank(s.back()) && !(s.size() > 1 && s[s.size() - 2] == '\\')) s.remove_suffix(1);
        };
        while (!value.empty() && isBlank(value.front())) value.remove_prefix(1);
        trimEnd(key);
        trimEnd(value);
        kv[unescape(key)] = unescape(value);
    }
    return kv;
}

// ---- numbers and ranges ----

// "5", "1-10", "10-", "-3" (up to 3), "(-10)-10"
std::optional<Range> range(std::string_view w) {
    size_t     i      = 0;
    auto const number = [&]() -> std::optional<long> {
        size_t const start = i;
        if (i < w.size() && w[i] == '(') {
            auto const close = w.find(')', i);
            if (close == std::string_view::npos) return std::nullopt;
            i = close + 1;
            return toLong(w.substr(start + 1, close - start - 1));
        }
        while (i < w.size() && std::isdigit(uint8_t(w[i]))) ++i;
        return toLong(w.substr(start, i - start));
    };
    Range      r;
    auto const lo = number();
    if (i == w.size()) {
        if (!lo) return std::nullopt;
        r.lo = r.hi = *lo;
        return r;
    }
    if ((!lo && i > 0) || w[i] != '-') return std::nullopt;
    ++i;
    bool const open = i == w.size();
    auto const hi   = open ? std::nullopt : number();
    if (i != w.size() || (!open && !hi) || (!lo && !hi)) return std::nullopt;
    r.lo = lo.value_or(LONG_MIN);
    r.hi = hi.value_or(LONG_MAX);
    if (r.lo > r.hi) std::swap(r.lo, r.hi);
    return r;
}

std::vector<Range> ranges(std::string value, std::vector<std::string>& warnings) {
    std::vector<Range> out;
    bool const         percent = value.find('%') != std::string::npos; // "0-50%": the sign counts for all of it
    std::erase(value, '%');
    for (auto const& w : words(value)) {
        if (auto r = range(w)) {
            r->percent = percent;
            out.push_back(*r);
        } else warnings.push_back("bad range " + w);
    }
    return out;
}

bool inRanges(std::vector<Range> const& rs, double v) {
    if (rs.empty()) return true;
    return std::any_of(rs.begin(), rs.end(), [&](Range const& r) { return v >= r.lo && v <= r.hi; });
}

// A number as Java writes it: 1, 1b, 2.0f, true, #ff99cc, 0x1F.
std::optional<double> number(std::string_view s) {
    if (s == "true") return 1;
    if (s == "false") return 0;
    size_t const hex = s.starts_with('#') ? 1 : s.starts_with("0x") ? 2 : 0;
    if (hex) {
        uint32_t v = 0;
        auto     r = std::from_chars(s.data() + hex, s.data() + s.size(), v, 16);
        if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) return std::nullopt;
        return double(int32_t(v));
    }
    if (s.size() > 1 && std::string_view("bBsSlLfFdD").find(s.back()) != std::string_view::npos) s.remove_suffix(1);
    if (s.starts_with('+')) s.remove_prefix(1);
    // Only digits, so that "infinity" stays an id.
    bool digit = false;
    for (char c : s) {
        if (std::isdigit(uint8_t(c))) digit = true;
        else if (std::string_view("-+.eE").find(c) == std::string_view::npos) return std::nullopt;
    }
    if (!digit || std::isalpha(uint8_t(s.front()))) return std::nullopt;
    std::string const copy(s);
    char*             end = nullptr;
    double const      v   = std::strtod(copy.c_str(), &end);
    if (end != copy.c_str() + copy.size()) return std::nullopt;
    return v;
}

// ---- Java's old numbers ----

constexpr std::string_view kShapes[]   = {"small_ball", "large_ball", "star", "creeper", "burst"};
constexpr std::string_view kAxolotls[] = {"lucy", "wild", "gold", "cyan", "blue"};
constexpr std::string_view kEffects[]  = {
    "", "speed", "slowness", "haste", "mining_fatigue", "strength", "instant_health", "instant_damage", "jump_boost",
    "nausea", "regeneration", "resistance", "fire_resistance", "water_breathing", "invisibility", "blindness",
    "night_vision", "hunger", "weakness", "poison", "wither", "health_boost", "absorption", "saturation", "glowing",
    "levitation", "luck", "unluck", "slow_falling", "conduit_power", "dolphins_grace", "bad_omen", "hero_of_the_village",
    "darkness",
};
// Every enchantment, with its number before 1.13 (-1: newer).
constexpr std::pair<int, std::string_view> kEnchantments[] = {
    {0, "protection"}, {1, "fire_protection"}, {2, "feather_falling"}, {3, "blast_protection"}, {4, "projectile_protection"},
    {5, "respiration"}, {6, "aqua_affinity"}, {7, "thorns"}, {8, "depth_strider"}, {9, "frost_walker"}, {10, "binding_curse"},
    {16, "sharpness"}, {17, "smite"}, {18, "bane_of_arthropods"}, {19, "knockback"}, {20, "fire_aspect"}, {21, "looting"},
    {22, "sweeping_edge"}, {32, "efficiency"}, {33, "silk_touch"}, {34, "unbreaking"}, {35, "fortune"}, {48, "power"},
    {49, "punch"}, {50, "flame"}, {51, "infinity"}, {61, "luck_of_the_sea"}, {62, "lure"}, {65, "loyalty"}, {66, "impaling"},
    {67, "riptide"}, {68, "channeling"}, {70, "mending"}, {71, "vanishing_curse"}, {-1, "multishot"}, {-1, "piercing"},
    {-1, "quick_charge"}, {-1, "soul_speed"}, {-1, "swift_sneak"}, {-1, "wind_burst"}, {-1, "density"}, {-1, "breach"},
    {-1, "lunge"},
};

std::string enchantmentName(std::string const& id) {
    if (auto const n = toLong(id); n && *n >= 0)
        for (auto const& [number, name] : kEnchantments)
            if (number == *n) return std::string(name);
    return id;
}

// A potion's damage value before 1.9, which OptiFine still gives "damage" for potions:
// kind | 8192 | 32 (strong) | 64 (long) | 16384 (splash).
long potionDamage(std::string potion, bool splash) {
    static std::map<std::string, long, std::less<>> const kinds = {
        {"regeneration", 1}, {"swiftness", 2}, {"fire_resistance", 3}, {"poison", 4}, {"healing", 5}, {"night_vision", 6},
        {"weakness", 8}, {"strength", 9}, {"slowness", 10}, {"leaping", 11}, {"harming", 12}, {"water_breathing", 13},
        {"invisibility", 14},
    };
    long v = potion == "awkward" ? 16 : potion == "thick" ? 32 : potion == "mundane" ? 64 : 0;
    long extra = 0;
    if (potion.starts_with("strong_")) extra = 32, potion.erase(0, 7);
    else if (potion.starts_with("long_")) extra = 64, potion.erase(0, 5);
    if (auto const it = kinds.find(potion); it != kinds.end()) v = it->second | 8192 | extra;
    return splash ? v | 16384 : v;
}

// ---- condition paths ----

// Item NBT before 1.20.5 and the component each part became. "#" = one segment (a list index);
// what follows a match is kept. The first match counts.
constexpr std::pair<std::string_view, std::string_view> kNbt[] = {
    {"display.Name", "custom_name"},
    {"display.Lore", "lore"},
    {"display.color", "dyed_color"},
    {"Potion", "potion_contents.potion"},
    {"CustomPotionColor", "potion_contents.custom_color"},
    {"CustomPotionEffects.#.Id", "potion_contents.custom_effects.#.id"},
    {"CustomPotionEffects.#.Amplifier", "potion_contents.custom_effects.#.amplifier"},
    {"CustomPotionEffects.#.Duration", "potion_contents.custom_effects.#.duration"},
    {"CustomPotionEffects", "potion_contents.custom_effects"},
    {"custom_potion_effects", "potion_contents.custom_effects"},
    {"Effects.#.EffectId", "suspicious_stew_effects.#.id"},
    {"Effects.#.EffectDuration", "suspicious_stew_effects.#.duration"},
    {"Effects", "suspicious_stew_effects"},
    {"effects", "suspicious_stew_effects"},
    {"Fireworks.Flight", "fireworks.flight_duration"},
    {"Fireworks.Explosions.#.Type", "fireworks.explosions.#.shape"},
    {"Fireworks.Explosions.#.Colors", "fireworks.explosions.#.colors"},
    {"Fireworks.Explosions.#.FadeColors", "fireworks.explosions.#.fade_colors"},
    {"Fireworks.Explosions.#.Flicker", "fireworks.explosions.#.has_twinkle"},
    {"Fireworks.Explosions.#.Trail", "fireworks.explosions.#.has_trail"},
    {"Fireworks.Explosions", "fireworks.explosions"},
    {"Fireworks", "fireworks"},
    {"Explosion.Type", "firework_explosion.shape"},
    {"Explosion.Colors", "firework_explosion.colors"},
    {"Explosion.FadeColors", "firework_explosion.fade_colors"},
    {"Explosion.Flicker", "firework_explosion.has_twinkle"},
    {"Explosion.Trail", "firework_explosion.has_trail"},
    {"Explosion", "firework_explosion"},
    {"Enchantments", "enchantments"},
    {"ench", "enchantments"},
    {"StoredEnchantments", "stored_enchantments"},
    {"Damage", "damage"},
    {"Unbreakable", "unbreakable"},
    {"RepairCost", "repair_cost"},
    {"CustomModelData", "custom_model_data"},
    {"map", "map_id"},
    {"Trim", "trim"},
    {"ChargedProjectiles", "charged_projectiles"},
    {"title", "written_book_content.title"},
    {"author", "written_book_content.author"},
    {"generation", "written_book_content.generation"},
    {"pages", "written_book_content.pages"},
    {"instrument", "instrument"},
    {"Variant", "bucket_entity_data.Variant"},
    {"Age", "bucket_entity_data.Age"},
    {"Health", "bucket_entity_data.Health"},
    {"BucketVariantTag", "bucket_entity_data.BucketVariantTag"},
    {"HuntingCooldown", "bucket_entity_data.HuntingCooldown"},
};
// Different spellings of one component between Java versions.
constexpr std::pair<std::string_view, std::string_view> kComponents[] = {
    {"dyed_color.rgb", "dyed_color"},
    {"written_book_content.title.raw", "written_book_content.title"},
    {"axolotl/variant", "bucket_entity_data.Variant"},
};

std::optional<std::string> translate(std::string const& path, auto const& table) {
    auto const have = segments(path);
    for (auto const& [from, to] : table) {
        auto const want = segments(std::string(from));
        if (want.size() > have.size()) continue;
        std::string index;
        bool        same = true;
        for (size_t i = 0; i < want.size() && same; ++i) {
            if (want[i] == "#") index = have[i];
            else same = want[i] == have[i];
        }
        if (!same) continue;
        std::string out(to);
        if (auto const at = out.find('#'); at != std::string::npos) out.replace(at, 1, index);
        for (size_t i = want.size(); i < have.size(); ++i) out += "." + have[i];
        return out;
    }
    return std::nullopt;
}

// "components.minecraft:x.~y" / "nbt.X" -> the path Facts::component gets; nullopt for other keys.
std::optional<std::string> conditionPath(std::string key) {
    bool const nbt = key.starts_with("nbt.");
    if (!nbt && !key.starts_with("components.") && !key.starts_with("component.")) return std::nullopt;
    key.erase(0, key.find('.') + 1);
    std::string path;
    for (auto s : segments(key)) {
        if (s.starts_with('~')) s.erase(0, 1); // OptiFine's short "minecraft:"
        path += (path.empty() ? "" : ".") + stripMc(std::move(s));
    }
    if (nbt) {
        auto known = translate(path, kNbt);
        return known ? *known : "nbt." + path;
    }
    if (path == "potion_contents") return "potion_contents.potion"; // the short form with just the id
    if (auto same = translate(path, kComponents)) return same;
    return path;
}

std::string root(std::string const& path) { return path.substr(0, path.find('.')); }

// Texts people write: compared as they are, never as numbers or ids.
bool isText(std::string const& path) {
    auto const r = root(path);
    return !path.ends_with(".count")
        && (r == "custom_name" || r == "lore" || path.starts_with("written_book_content.title")
            || path.starts_with("written_book_content.author") || path.starts_with("written_book_content.pages"));
}

// ---- values ----

std::string unquote(std::string s) {
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) s = s.substr(1, s.size() - 2);
    return s;
}

// The other ways Java writes the same value, so that each kind of test can meet the pack's.
std::vector<std::string> textForms(ValueMatch const& m, std::string const& value) {
    std::vector<std::string> out{value};
    if (value.find("\u00a7") != std::string::npos && m.text.find("\u00a7") == std::string::npos) {
        // Java names carry their colours apart from the text.
        std::string plain;
        for (size_t i = 0; i < value.size();) {
            size_t const at = i;
            if (nextUtf8(value, i).value_or(0) == 0xA7) {
                if (i < value.size() && !nextUtf8(value, i)) ++i; // the code letter
            } else {
                if (i == at) ++i;
                plain.append(value, at, i - at);
            }
        }
        out.push_back(std::move(plain));
    }
    if (m.raw || m.text.find('"') != std::string::npos) // text components as JSON
        for (size_t i = 0, n = out.size(); i < n; ++i) {
            std::string const quoted = '"' + out[i] + '"', json = "{\"text\":" + quoted + "}";
            out.insert(out.end(), {quoted, json, "'" + quoted + "'", "'" + json + "'"});
        }
    return out;
}

std::vector<std::string> valueForms(ValueMatch const& m, std::string const& path, std::string const& value) {
    std::string const        v = stripMc(unquote(value));
    std::vector<std::string> out{value};
    auto const               add = [&](std::string s) {
        if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(std::move(s));
    };
    auto const numbered = [&](std::span<std::string_view const> names) { // an id and its old number
        for (size_t i = 0; i < names.size(); ++i)
            if (!names[i].empty() && (v == names[i] || number(v) == double(i))) add(std::string(names[i])), add(std::to_string(i));
    };
    add(v);
    if (number(v)) {
        if (v.size() > 1 && std::isalpha(uint8_t(v.back())) && v != "true" && v != "false") add(v.substr(0, v.size() - 1)); // 1b -> 1
    } else if (!v.empty() && std::islower(uint8_t(v.front())) && v.find_first_of(": ") == std::string::npos) add("minecraft:" + v);
    if (path.ends_with(".shape")) numbered(kShapes);
    else if (path == "bucket_entity_data.Variant") numbered(kAxolotls);
    else if (path.ends_with(".id") && (path.starts_with("suspicious_stew_effects.") || path.starts_with("potion_contents.custom_effects.")))
        numbered(kEffects);
    if (m.raw)
        for (size_t i = 0, n = out.size(); i < n; ++i)
            if (!number(out[i])) add('"' + out[i] + '"');
    return out;
}

bool sameValue(std::string const& want, std::string const& have) {
    if (want == have || stripMc(unquote(want)) == stripMc(unquote(have))) return true;
    auto const a = number(unquote(want));
    return a && a == number(unquote(have));
}

// Whether a condition holds. known: nullopt means "the item has none", not "cannot tell".
bool holds(ValueMatch const& m, std::string const& path, Values const& values, bool known) {
    if (!values && !known) return false;
    bool any = false;
    if (m.kind == ValueMatch::Kind::Exists) any = values.has_value() == m.exists;
    else if (values)
        for (auto const& value : *values) {
            bool const text = isText(path);
            for (auto const& form : text ? textForms(m, value) : valueForms(m, path, value))
                if (m.matches(form) || (!text && m.kind == ValueMatch::Kind::Exact && sameValue(m.text, form))) any = true;
            if (any) break;
        }
    return any != m.negate;
}

// What the other facts say about a path.
Values derived(std::string const& path, Facts const& f) {
    auto const one = [](std::string s) { return Values(std::vector<std::string>{std::move(s)}); };
    if (path == "custom_name") return f.name ? one(*f.name) : std::nullopt;
    if (path == "potion_contents.potion") {
        auto p = f.potion ? f.potion() : std::nullopt;
        return p ? one(*p) : std::nullopt;
    }
    if (path == "damage" && f.maxDamage > 0) return one(std::to_string(f.damage));
    if (path == "max_damage" && f.maxDamage > 0) return one(std::to_string(f.maxDamage));
    if ((path == "suspicious_stew_effects.0.id" || path == "suspicious_stew_effects.*.id") && f.stewEffect) return one(*f.stewEffect);
    // "levels.<id>", "<id>" (1.21.5), and the old list's "<index>.id" and "<index>.lvl" (the order
    // is not known here, so an index means any). Books store theirs under a name of its own.
    if (f.enchantLevel && root(path) == (f.id == "enchanted_book" ? "stored_enchantments" : "enchantments")) {
        auto part = segments(path);
        part.erase(part.begin());
        if (!part.empty() && part[0] == "levels") part.erase(part.begin());
        bool const any = part.empty() || part[0] == "*" || toLong(part[0]);
        if (part.size() > (any ? 2u : 1u)) return std::nullopt;
        if (!any) {
            int const level = f.enchantLevel(part[0]);
            return level > 0 ? one(std::to_string(level)) : std::nullopt;
        }
        std::vector<std::string> ids, levels;
        for (auto const& [number, name] : kEnchantments)
            if (int const level = f.enchantLevel(std::string(name)); level > 0) {
                ids.push_back(std::string(name));
                if (number >= 0) ids.push_back(std::to_string(number));
                levels.push_back(std::to_string(level));
            }
        if (levels.empty()) return std::nullopt;
        if (part.empty()) return std::vector<std::string>{};
        return part.size() == 2 && part[1] == "id" ? ids : levels;
    }
    return std::nullopt;
}

// ---- parsing ----

std::optional<ValueMatch> valueMatch(std::string v, std::vector<std::string>& warnings, std::string& error) {
    using Kind = ValueMatch::Kind;
    ValueMatch m;
    auto const prefix = [&](std::string_view p) {
        if (!v.starts_with(p)) return false;
        v.erase(0, p.size());
        return true;
    };
    m.negate = prefix("!");
    m.raw    = prefix("raw:");
    if (prefix("pattern:")) m.kind = Kind::Pattern;
    else if (prefix("ipattern:")) m.kind = Kind::Pattern, m.ignoreCase = true;
    else if (prefix("regex:")) m.kind = Kind::Regex;
    else if (prefix("iregex:")) m.kind = Kind::Regex, m.ignoreCase = true;
    else if (prefix("range:")) m.kind = Kind::Range;
    else if (prefix("exists:")) m.kind = Kind::Exists;
    m.text = v;
    if (m.kind == Kind::Regex) {
        if (prefix("(?i)")) m.ignoreCase = true; // the one inline flag C++ can follow
        auto compiled = std::make_shared<ValueMatch::Compiled>();
        try {
            auto const flags = std::regex_constants::ECMAScript | std::regex_constants::optimize;
            compiled->re.assign(wide(v), m.ignoreCase ? flags | std::regex_constants::icase : flags);
        } catch (std::regex_error const&) {
            error = "bad regular expression " + m.text;
            return std::nullopt;
        }
        m.compiled = std::move(compiled);
    } else if (m.kind == Kind::Range) {
        m.ranges = ranges(v, warnings);
        if (m.ranges.empty()) {
            error = "bad range " + v;
            return std::nullopt;
        }
    } else if (m.kind == Kind::Exists) {
        m.exists = v != "false";
        if (v != "true" && v != "false") warnings.push_back("exists:" + v + " is read as exists:true");
    }
    return m;
}

// "a/./b/../c" -> "a/c"
std::string normal(std::string const& path) {
    std::vector<std::string> parts;
    for (size_t start = 0; start <= path.size();) {
        auto const  slash = std::min(path.find('/', start), path.size());
        std::string part  = path.substr(start, slash - start);
        start             = slash + 1;
        if (part == ".." && !parts.empty()) parts.pop_back();
        else if (!part.empty() && part != "." && part != "..") parts.push_back(std::move(part));
    }
    std::string out;
    for (auto const& p : parts) out += (out.empty() ? "" : "/") + p;
    return out;
}

// The pack file a texture or model property means. folder: "textures" or "models", where Java
// looks for names like "item/x". The places are Java's, in the order of what is likely; the
// first one that exists is taken.
std::string assetPath(std::string name, std::string const& dir, std::string const& folder, std::string const& extension,
                      std::function<bool(std::string const&)> const& exists) {
    std::replace(name.begin(), name.end(), '\\', '/');
    if (!name.ends_with(extension)) name += extension;
    if (name.starts_with("./") || name.starts_with("../")) return normal(dir + name);
    if (name.starts_with("/~")) name.erase(0, 1);
    if (name.starts_with("~/")) return normal("assets/minecraft/optifine/" + name.substr(2));
    if (name.starts_with("/")) name.erase(0, 1);
    if (name.starts_with("assets/")) return normal(name);

    std::string space = "minecraft";
    bool        named = false;
    if (auto const colon = name.find(':'); colon != std::string::npos) {
        space = name.substr(0, colon);
        name.erase(0, colon + 1);
        named = true;
    }
    auto const        slash  = name.find('/');
    std::string const first  = slash == std::string::npos ? std::string{} : name.substr(0, slash);
    std::string const assets = "assets/" + space + "/", full = normal(assets + name), typed = normal(assets + folder + "/" + name),
                      local = normal(dir + name);
    static constexpr std::string_view kOwn[]     = {"optifine", "mcpatcher", "textures", "models"};
    static constexpr std::string_view kVanilla[] = {"item", "items", "block", "blocks", "entity", "gui", "painting", "particle", "mob_effect"};
    auto const has = [&](auto const& list) { return std::find(std::begin(list), std::end(list), first) != std::end(list); };
    std::vector<std::string> places;
    if (has(kOwn)) places = {full, typed, local};
    else if (named || has(kVanilla) || (folder == "models" && !first.empty())) places = {typed, full, local};
    else places = {local, full, typed};
    if (exists)
        for (auto const& p : places)
            if (exists(p)) return p;
    return places.front();
}

} // namespace

bool ValueMatch::matches(std::string const& value) const {
    switch (kind) {
    case Kind::Exact: return ignoreCase ? lower(wide(value)) == lower(wide(text)) : value == text;
    case Kind::Pattern:
        return ignoreCase ? wildcard(lower(wide(text)), lower(wide(value))) : wildcard(wide(text), wide(value));
    case Kind::Regex:
        try {
            return compiled && std::regex_match(wide(value), compiled->re);
        } catch (std::regex_error const&) { // too complex for this value
            return false;
        }
    case Kind::Range: {
        auto const v = number(value);
        return v && inRanges(ranges, *v);
    }
    case Kind::Exists: return exists;
    }
    return false;
}

bool knownComponent(std::string const& path) {
    static constexpr std::string_view kRoots[] = {
        "custom_name", "lore", "damage", "max_damage", "unbreakable", "repair_cost", "enchantments", "stored_enchantments",
        "potion_contents", "suspicious_stew_effects", "fireworks", "firework_explosion", "instrument", "bucket_entity_data",
        "dyed_color", "map_id", "trim", "charged_projectiles", "written_book_content",
    };
    return std::find(std::begin(kRoots), std::end(kRoots), root(path)) != std::end(kRoots);
}

std::optional<Rule> parse(std::string const& path, std::string const& text, std::string& error,
                          std::function<bool(std::string const&)> const& exists) {
    auto const kv = properties(text);
    // The first of these keys with a value ("damage=" says nothing).
    auto const get = [&](std::initializer_list<char const*> keys) -> std::string const* {
        for (auto const* key : keys)
            if (auto const it = kv.find(key); it != kv.end() && !it->second.empty()) return &it->second;
        return nullptr;
    };

    Rule r;
    r.file                = path;
    auto const        cut = path.rfind('/');
    std::string const dir = cut == std::string::npos ? std::string{} : path.substr(0, cut + 1);
    std::string       base = cut == std::string::npos ? path : path.substr(cut + 1);
    if (base.ends_with(".properties")) base.resize(base.size() - 11);

    if (auto const* t = get({"type"}); t && *t != "item") {
        error = "type " + *t + " is not supported yet";
        return std::nullopt;
    }
    if (auto const* items = get({"items", "matchItems"}))
        for (auto const& w : words(*items)) r.items.push_back(stripMc(w));
    if (r.items.empty()) r.items.push_back(base);

    // Without a plain "texture=", the form for the item at rest ("texture.bow_standby=") is its icon;
    // the others (a drawn bow) are not.
    auto const resting = [&](std::string const& key) -> std::string const* {
        if (auto const* plain = get({key.c_str()})) return plain;
        for (auto const& item : r.items) {
            std::string const bottle = item == "potion" ? "potion_bottle_drinkable"
                                     : item == "splash_potion" ? "potion_bottle_splash" : "potion_bottle_lingering";
            for (auto const& name : {item, item + "_standby", item + "_uncast", item.ends_with("potion") ? bottle : item})
                if (auto const* form = get({(key + "." + name).c_str()})) return form;
        }
        return nullptr;
    };
    auto const* texture = resting("texture");
    if (!texture) texture = resting("tile");
    auto const* model = get({"model"});
    if (!model && !texture) model = resting("model");
    auto const modelRef = [&](std::string const& text) {
        std::string ref = assetPath(text, dir, "models", ".json", exists);
        // Models of the pack's or the game's models folder go by name.
        if (constexpr std::string_view models = "assets/minecraft/models/"; ref.starts_with(models))
            ref = ref.substr(models.size(), ref.size() - models.size() - 5);
        return ref;
    };
    if (texture) r.texture = assetPath(*texture, dir, "textures", ".png", exists);
    if (model) r.model = modelRef(*model);
    for (auto const& item : r.items) {
        std::vector<std::string> names;
        if (item == "bow" || item == "crossbow")
            for (char const* end : {"_pulling_0", "_pulling_1", "_pulling_2"}) names.push_back(item + end);
        if (item == "crossbow") names.insert(names.end(), {"crossbow_arrow", "crossbow_firework"});
        if (item == "fishing_rod") names.push_back("fishing_rod_cast");
        for (auto const& name : names) {
            auto const* t = get({("texture." + name).c_str(), ("tile." + name).c_str()});
            auto const* m = get({("model." + name).c_str()});
            if (t || m) r.forms[name] = {t && !m ? assetPath(*t, dir, "textures", ".png", exists) : std::string{}, m ? modelRef(*m) : std::string{}};
        }
    }
    if (r.model.empty() && r.texture.empty()) { // named like the file
        if (exists && exists(dir + base + ".json")) r.model = dir + base + ".json";
        else r.texture = dir + base + ".png";
    }

    auto const readRanges = [&](std::initializer_list<char const*> keys, std::vector<Range>& out) {
        auto const* v = get(keys);
        if (!v) return true;
        out = ranges(*v, r.warnings);
        if (out.empty()) error = std::string("bad ") + *keys.begin() + " " + *v; // must not match everything
        return !out.empty();
    };
    if (!readRanges({"damage"}, r.damage) || !readRanges({"stackSize", "stack_size", "amount"}, r.stackSize)
        || !readRanges({"enchantmentLevels", "enchantment_levels"}, r.enchantmentLevels))
        return std::nullopt;
    if (auto const* v = get({"damageMask", "damage_mask"})) {
        if (auto const mask = toLong(*v)) r.damageMask = *mask;
        else r.warnings.push_back("bad damageMask " + *v);
    }
    if (auto const* ids = get({"enchantmentIDs", "enchantments"}))
        for (auto const& w : words(*ids)) r.enchantmentIds.push_back(enchantmentName(stripMc(w)));
    if (auto const* v = get({"weight", "cit_weight", "citWeight"})) {
        if (auto const weight = toLong(*v)) r.weight = int(*weight);
        else r.warnings.push_back("bad weight " + *v);
    }
    if (auto const* v = get({"hand"})) {
        if (*v == "main" || *v == "mainhand" || *v == "main_hand") r.hand = Hand::Main;
        else if (*v == "off" || *v == "offhand" || *v == "off_hand") r.hand = Hand::Off;
        else if (*v != "any" && *v != "either" && *v != "*") r.warnings.push_back("bad hand " + *v);
    }

    for (auto const& [key, value] : kv) {
        auto where = conditionPath(key);
        if (!where) continue;
        auto test = valueMatch(value, r.warnings, error);
        if (!test) return std::nullopt;
        if (*where == "custom_name" && !r.name) {
            r.name = std::move(*test);
            continue;
        }
        if (*where == "potion_contents.potion" && r.potions.empty() && test->kind == ValueMatch::Kind::Exact && !test->negate) {
            for (auto const& w : words(unquote(test->text))) r.potions.push_back(stripMc(w));
            if (!r.potions.empty()) continue;
        }
        if (!knownComponent(*where)) r.warnings.push_back("condition " + key + " has no Bedrock counterpart, the rule will not match");
        r.conditions.push_back({std::move(*where), std::move(*test)});
    }
    return r;
}

bool matches(Rule const& rule, Facts const& f) {
    if (std::find(rule.items.begin(), rule.items.end(), f.id) == rule.items.end()) return false;
    if (rule.hand != Hand::Any && (rule.hand == Hand::Off) != f.offHand) return false;
    if (!inRanges(rule.stackSize, double(f.count))) return false;
    if (!rule.damage.empty()) {
        long value = f.damage;
        if (f.potion) value = potionDamage(stripMc(f.potion().value_or("")), f.id == "splash_potion");
        if (rule.damageMask) value &= rule.damageMask;
        // Rounded down, as OptiFine does: 49.9% is not yet in "50%-100%".
        if (rule.damage.front().percent) value = f.maxDamage > 0 ? long(int64_t(value) * 100 / f.maxDamage) : 0;
        if (!inRanges(rule.damage, double(value))) return false;
    }
    if (rule.name && !holds(*rule.name, "custom_name", derived("custom_name", f), true)) return false;
    if (!rule.enchantmentIds.empty() || !rule.enchantmentLevels.empty()) {
        if (!f.enchantLevel) return false;
        auto const fits = [&](std::string const& id) {
            int const level = f.enchantLevel(id);
            return level > 0 && inRanges(rule.enchantmentLevels, level);
        };
        bool const any = rule.enchantmentIds.empty()
                           ? std::any_of(std::begin(kEnchantments), std::end(kEnchantments), [&](auto const& e) { return fits(std::string(e.second)); })
                           : std::any_of(rule.enchantmentIds.begin(), rule.enchantmentIds.end(), fits);
        if (!any) return false;
    }
    if (!rule.potions.empty()) {
        auto p = f.potion ? f.potion() : std::nullopt;
        if (!p || std::find(rule.potions.begin(), rule.potions.end(), stripMc(*p)) == rule.potions.end()) return false;
    }
    for (auto const& c : rule.conditions) {
        auto values = f.component ? f.component(c.path) : std::nullopt;
        if (!values) values = derived(c.path, f);
        if (!holds(c.value, c.path, values, knownComponent(c.path))) return false;
    }
    return true;
}

} // namespace tessera::cit
