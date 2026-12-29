#include "core/entity/Cem.h"

#include "core/entity/Molang.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace tessera::entity {
namespace {

using Json = nlohmann::ordered_json;
using Vec  = std::array<double, 3>;
using Read = std::function<std::optional<std::string>(std::string const&)>;

constexpr double           kDegrees  = 57.29577951308232;
constexpr std::string_view kFolders[] = {"assets/minecraft/optifine/cem/", "assets/minecraft/emf/cem/"};
constexpr std::string_view kTextures  = "assets/minecraft/textures/entity/";

// How Java makes a baby of the grown mob's model (since 1.21.2): the whole model smaller, or its
// parts moved and made smaller, the head less so (it stays large). Java's own numbers.
struct Baby {
    enum Kind { None, Whole, Parts } kind = None;
    double body = .5, bodyY = 24, head = 1, headY = 0, headZ = 0;
};
constexpr Baby whole(double scale) { return {Baby::Whole, scale}; }
constexpr Baby parts(double headY, double headZ, double head = 1) { return {Baby::Parts, .5, 24, head, headY, headZ}; }
constexpr Baby kHumanoid = parts(16, 0, .75);
constexpr Baby kHorse{Baby::Parts, .5, 20, .55, 16.2, 1.36};

struct Mob {
    char const* name;
    char const* file;
    char const* models;
    char const* textures;
    char const* material;
    Baby        baby  = {};
    char const* layer = "";  // drawn over it: "key|.jem|texture|when"
    double      grown = 0;   // Java's size of the grown mob where Bedrock keeps it out of its files
};
#include "core/entity/Mobs.inc"

// Java's parts inside other parts, and where they sit in them (none: where the .jem puts them).
struct Nest {
    char const* part;
    char const* in;
    bool        placed;
    Vec         at;
};
constexpr Nest kNest[] = {
    {"headwear", "head", true, {0, 0, 0}},       {"hat", "head", true, {0, 0, 0}},           {"nose", "head", true, {0, -2, 0}},
    {"headwear2", "headwear", true, {0, 0, 0}},  {"bodywear", "body", true, {0, 0, 0}},      {"jacket", "body", true, {0, 0, 0}},
    {"left_sleeve", "left_arm", true, {0, 0, 0}}, {"right_sleeve", "right_arm", true, {0, 0, 0}}, {"left_pants", "left_leg", true, {0, 0, 0}},
    {"right_pants", "right_leg", true, {0, 0, 0}}, {"left_ear", "head", false, {}},          {"right_ear", "head", false, {}},
    {"lower_beak", "head", false, {}},
};
Nest const* nestOf(std::string const& part) {
    for (auto const& n : kNest)
        if (part == n.part) return &n;
    return nullptr;
}
// Java's places of a two-legged mob's parts.
std::map<std::string, Vec> const kBiped = {{"head", {0, 0, 0}},      {"body", {0, 0, 0}},         {"right_arm", {-5, 2, 0}},
                                           {"left_arm", {5, 2, 0}},  {"right_leg", {-1.9, 12, 0}}, {"left_leg", {1.9, 12, 0}}};
// Bedrock's bones that armour and held items go by: name, the part they sit in, pivot.
struct Slot {
    char const* name;
    char const* part;
    Vec         pivot;
};
constexpr Slot kSlots[] = {
    {"head", "head", {0, 24, 0}},           {"hat", "head", {0, 24, 0}},             {"helmet", "head", {0, 24, 0}},
    {"body", "body", {0, 24, 0}},           {"waist", "body", {0, 12, 0}},           {"bodyArmor", "body", {0, 24, 0}},
    {"belt", "body", {0, 24, 0}},           {"rightArm", "right_arm", {-5, 22, 0}},  {"rightItem", "right_arm", {-6, 15, 1}},
    {"rightArmArmor", "right_arm", {-5, 22, 0}}, {"leftArm", "left_arm", {5, 22, 0}}, {"leftItem", "left_arm", {6, 15, 1}},
    {"leftArmArmor", "left_arm", {5, 22, 0}}, {"rightLeg", "right_leg", {-1.9, 12, 0}}, {"rightLegging", "right_leg", {-1.9, 12, 0}},
    {"rightBoot", "right_leg", {-1.9, 12, 0}}, {"leftLeg", "left_leg", {1.9, 12, 0}}, {"leftLegging", "left_leg", {1.9, 12, 0}},
    {"leftBoot", "left_leg", {1.9, 12, 0}},
};
// Bedrock's armour for babies is made to the size of its own baby models: these bones carry it onto
// Java's baby, whose parts are the grown mob's made half as large (the head three quarters).
struct Small {
    char const* name;
    Vec         pivot, move, size;
};
constexpr Small kSmallArmor[] = {
    {"head", {0, 9, .5}, {0, 15, 0}, {4.0 / 3, 4.0 / 3, 4.0 / 3}}, {"body", {0, 6, 0}, {0, 10.8, -.5}, {2, 2.4, 2}},
    {"rightArm", {-4, 9, .5}, {-2, 14.28, -.5}, {2, 2.4, 2}},      {"leftArm", {4, 9, .5}, {2, 14.28, -.5}, {2, 2.4, 2}},
    {"rightLeg", {-1.5, 4, .5}, {-.4, 7.4, -.5}, {2, 3, 2}},       {"leftLeg", {1.5, 4, .5}, {.4, 7.4, -.5}, {2, 3, 2}},
};
// Babies with a model of their own (Java 26.1) are Bedrock's in size and place, so its armour fits
// as it is, and items are held where Bedrock's own babies hold them (right hand).
constexpr std::pair<std::string_view, Vec> kBabyHands[] = {
    {" piglin zombified_piglin ", {-4, 6, .5}}, {" zombie_villager ", {-3, 4.75, 0}}, {"", {-3, 6.5, 0}}};
constexpr std::string_view kBipeds = " zombie husk drowned zombie_villager skeleton stray stray_outer wither_skeleton enderman witch villager wandering_trader vindicator "
                                     "pillager evoker piglin zombified_piglin ";
constexpr std::string_view kFourLegged = " cow pig sheep wolf fox goat turtle ravager creeper ";
constexpr std::string_view kFourNamed  = " cat hoglin zoglin horse donkey mule skeleton_horse zombie_horse "; // whose legs have names
// Parts Java keeps inside another one, and models it places higher or lower than the .jem says.
constexpr char const* kInside[][3] = {{"vex", "right_arm", "body"}, {"vex", "left_arm", "body"}, {"allay", "right_arm", "body"}, {"allay", "left_arm", "body"}, {"bee", "torso", "body"}};
// Java makes these mobs larger or smaller about the ground, which moves the root; packs that place
// the root say so in their numbers.
constexpr std::pair<char const*, double> kSizes[] = {{"horse", 1.1}, {"donkey", .87}, {"mule", .92}};
struct Offset {
    char const* jem;
    char const* part;
    double      y;
};
constexpr Offset kOffsets[] = {{"vex", "body", 2.5},        {"allay", "body", -23.5},   {"frog", "left_leg", -24},
                               {"frog", "right_leg", -24}, {"frog", "left_arm", -22}, {"frog", "right_arm", -22}};

bool among(std::string_view list, std::string const& word) { return list.find(" " + word + " ") != std::string_view::npos; }

std::unordered_map<std::string, char const*> const kParams = {
    {"pi", "3.14159265"}, {"true", "1.0"}, {"false", "0.0"}, {"e", "2.71828183"},
    {"limb_swing", "q.modified_distance_moved"}, {"limb_speed", "q.modified_move_speed"},
    {"age", "(q.life_time*20.0)"}, {"time", "(q.time_stamp)"}, {"frame_time", "q.delta_time"},
    {"frame_counter", "(q.life_time*1000.0)"}, // packs only ask whether it changed
    {"head_yaw", "q.target_y_rotation"}, {"head_pitch", "q.target_x_rotation"},
    {"pos_x", "q.position(0)"}, {"pos_y", "q.position(1)"}, {"pos_z", "q.position(2)"},
    {"rot_x", "0.0"}, {"rot_y", "(q.body_y_rotation*0.01745329)"},
    {"player_pos_x", "q.position(0)"}, {"player_pos_y", "q.position(1)"}, {"player_pos_z", "(q.position(2)+20.0)"},
    {"player_rot_x", "0.0"}, {"player_rot_y", "0.0"},
    {"is_child", "q.is_baby"}, {"is_riding", "q.is_riding"}, {"is_ridden", "q.has_rider"}, {"is_on_ground", "q.is_on_ground"},
    {"is_in_ground", "0.0"}, {"is_in_water", "q.is_in_water"}, {"is_in_lava", "q.is_in_lava"}, {"is_hurt", "(q.hurt_time>0.0)"},
    {"hurt_time", "q.hurt_time"}, {"swing_progress", "v.attack_time"}, {"is_aggressive", "q.has_target"},
    {"is_sitting", "q.is_sitting"}, {"is_tamed", "q.is_tamed"}, {"is_sprinting", "q.is_sprinting"}, {"is_sneaking", "q.is_sneaking"},
    {"is_burning", "q.is_on_fire"}, {"is_alive", "q.is_alive"}, {"is_on_head", "0.0"}, {"is_on_shoulder", "0.0"}, {"is_casting", "q.is_casting"},
    {"health", "q.health"}, {"max_health", "q.max_health"}, {"death_time", "0.0"}, {"anger_time", "0.0"}, {"anger_time_start", "0.0"},
    {"rule_index", "0.0"}, {"id", "(v.tessera_seed*1000.0)"}, {"random(id)", "v.tessera_seed"}, {"is_invisible", "q.is_invisible"},
    {"is_wet", "q.is_in_water_or_rain"}, {"is_glowing", "0.0"}, {"dimension", "0.0"}, {"day_time", "(q.time_of_day*24000.0)"}, {"day_count", "q.day"},
    // Bedrock's own state, for kOwn
    {"tessera_grazing", "q.is_grazing"}, {"tessera_eat", "v.eat_anim"}, {"tessera_stand", "v.stand_anim"}, {"tessera_tail", "v.shake_tail"}, {"tessera_chested", "q.is_chested"},
};
constexpr std::string_view kChannels[] = {"tx", "ty", "tz", "rx", "ry", "rz", "sx", "sy", "sz", "visible"};
int channelOf(std::string_view c) {
    for (int i = 0; i < 10; ++i)
        if (kChannels[i] == c) return i;
    return -1;
}

std::vector<std::string> split(std::string const& s, char at) {
    std::vector<std::string> out;
    std::stringstream        in(s);
    for (std::string p; std::getline(in, p, at);) out.push_back(p);
    return out;
}
std::vector<std::pair<std::string, std::string>> pairs(std::string const& s) {
    std::vector<std::pair<std::string, std::string>> out;
    if (s == "@wolf") {
        for (char const* v : {"pale", "ashen", "black", "chestnut", "rusty", "snowy", "spotted", "striped", "woods"})
            for (char const* st : {"default", "angry", "tame"})
                out.emplace_back(std::string(v) + "_" + st, "wolf/wolf" + (std::string(v) == "pale" ? "" : "_" + std::string(v)) + (std::string(st) == "default" ? "" : "_" + std::string(st)));
        return out;
    }
    for (auto const& p : split(s, ','))
        if (auto at = p.find('='); at != std::string::npos) out.emplace_back(p.substr(0, at), p.substr(at + 1));
    return out;
}

Vec vec(Json const& m, char const* key) {
    Vec v{};
    if (auto it = m.find(key); it != m.end() && it->is_array())
        for (size_t i = 0; i < 3 && i < it->size(); ++i)
            if ((*it)[i].is_number()) v[i] = (*it)[i].get<double>();
    return v;
}
std::string text(Json const& m, char const* key) {
    auto it = m.find(key);
    return it != m.end() && it->is_string() ? it->get<std::string>() : std::string();
}
Json list(Vec const& v) { return Json::array({v[0], v[1], v[2]}); }
double tidy(double v) { return std::round(v * 1e5) / 1e5; }

struct Bone {
    std::string id, parent;
    Vec         pivot{};
    Vec         rot{};   // Java's, in degrees, as Bedrock wants them
    Vec         rest{};  // where Java has the part (y down, from its parent)
    Vec         start{}; // the same for the mob shown (a baby's differ)
    double      size  = 1;
    double      given = 1; // of the size its maths say, what the game gives the mob already
    bool        part  = false; // one of Java's own
    bool        moved = false; // a baby's part: placed by the animation whether the pack moves it or not
    Json        cubes = Json::array();
};

class Source {
public:
    explicit Source(java::Assets const& packs) : mPacks(packs) {}
    std::optional<std::string> file(std::string name) const {
        if (name.starts_with("./")) name = name.substr(2);
        if (name.starts_with("minecraft:")) name = name.substr(10);
        if (name.find('/') != std::string::npos)
            if (auto t = mPacks.read("assets/minecraft/" + name)) return t;
        for (auto f : kFolders)
            if (auto t = mPacks.read(std::string(f) + name)) return t;
        return std::nullopt;
    }
    Json json(std::string const& name) const {
        auto const t = file(name);
        if (!t) throw std::runtime_error("missing " + name);
        Json j = Json::parse(*t, nullptr, false, true);
        if (!j.is_object()) throw std::runtime_error("cannot read " + name);
        return j;
    }
    bool has(std::string const& jem) const { return file(jem + ".jem").has_value(); }
    std::optional<std::string> texture(std::string const& name) const { return mPacks.read(std::string(kTextures) + name + ".png"); }

private:
    java::Assets const& mPacks;
};

struct Model {
    std::string                                      key;
    std::map<std::string, Bone>                      bones;
    std::vector<std::string>                         order;
    std::vector<std::pair<std::string, std::string>> maths; // target, expression
    size_t                                           ownMaths = 0;
    double                                           width = 64, height = 32;
    bool                                             biped = false, small = false;
    bool                                             tiny = false; // a baby drawn at its own size, not the grown mob's made smaller
    size_t                                           attached = 0; // parts that add to Java's own shape

    Model(Source const& source, std::string const& jem, Baby const& baby = {}, bool ownSize = false) : key(jem), biped(among(kBipeds, jem)), tiny(ownSize) {
        std::string grown = jem.ends_with("_baby") ? jem.substr(0, jem.size() - 5) : jem;
        biped             = among(kBipeds, grown);
        key               = grown;
        small             = biped && baby.kind == Baby::Parts && !tiny;
        Json const j = source.json(jem + ".jem");
        if (auto it = j.find("textureSize"); it != j.end() && it->is_array() && it->size() == 2) width = (*it)[0].get<double>(), height = (*it)[1].get<double>();
        Vec root{};
        for (auto const& [name, size] : kSizes)
            if (key == name && !tiny) root[1] = 24.016 * (1 - size);
        add("root", "", {0, 24, 0}, {}, root);
        std::vector<Json> models;
        std::set<std::string> have;
        if (auto it = j.find("models"); it != j.end() && it->is_array())
            for (auto const& m : *it)
                if (m.is_object() && !text(m, "part").empty()) {
                    models.push_back(m), have.insert(text(m, "part"));
                    if (auto a = m.find("attach"); text(m, "part") != "root" && a != m.end() && (*a == true || *a == "true")) ++attached; // the root has no shape in Java
                }
        // The parts that sit in others come after them.
        auto rank = [&](Json const& m) {
            auto const  part = text(m, "part");
            auto const* n    = nestOf(part);
            return part == "headwear2" ? 2 : n && have.contains(n->in) ? 1 : 0;
        };
        std::stable_sort(models.begin(), models.end(), [&](Json const& a, Json const& b) { return rank(a) < rank(b); });
        auto const babys = [&](std::string_view target) {
            return tiny && std::any_of(std::begin(kOwnBaby), std::end(kOwnBaby), [&](Own const& o) { return target == o.target && among(o.jem, key); });
        };
        for (auto const& o : kOwn)
            if (among(o.jem, key) && !babys(o.target)) maths.emplace_back(o.target, o.maths);
        if (tiny)
            for (auto const& o : kOwnBaby)
                if (among(o.jem, key)) maths.emplace_back(o.target, o.maths);
        if (tiny && biped) seatHead(models);
        if (key == "blaze")
            for (int i = 0; i < 12; ++i)
                maths.emplace_back("stick" + std::to_string(i + 1) + ".ty", std::to_string(i < 4 ? -2 : i < 8 ? 2 : 11) + "+cos((" + std::to_string(i * 2) + "+age)/4)");
        ownMaths = maths.size();
        for (auto const& given : models) {
            Json m = given;
            if (auto const model = text(given, "model"); !model.empty()) {
                Json body = source.json(model.find('.', 2) == std::string::npos ? model + ".jpm" : model);
                collect(body);
                for (auto const& [k, v] : given.items())
                    if (k != "model" && k != "animations") body[k] = v;
                m = std::move(body);
            }
            place(m, baby);
            collect(given);
        }
        // Java makes a cat .8 as large at its root and packs may say it again; Bedrock's is so by itself.
        if (key == "cat" && !tiny && std::any_of(maths.begin(), maths.end(), [](auto const& m) { return m.first == "root.sx"; })) {
            Bone& b   = bones.at("root");
            b.given   = .8;
            b.rest[1] = b.start[1] = 24.016 * .2;
        }
        usual();
    }

    // How much there is of it, to tell a baby's own model from the grown mob's.
    double volume() const {
        double v = 0;
        for (auto const& [id, b] : bones)
            for (auto const& c : b.cubes) v += c["size"][0].get<double>() * c["size"][1].get<double>() * c["size"][2].get<double>();
        return v;
    }

    // Java keeps its own shape for the parts a .jem leaves out or only adds to. Those shapes are not
    // here to draw, so a mob is converted only when the pack has all of it.
    std::string missing() const {
        if (attached * 2 > size_t(std::count_if(bones.begin(), bones.end(), [](auto const& b) { return b.second.part; }))) return "it adds to Java's own model";
        auto lacks = [&](char const* part) {
            auto it = bones.find(part);
            return it == bones.end() || !it->second.part;
        };
        std::vector<char const*> needed;
        if (biped) needed = {"head", "body", "right_leg", "left_leg"};
        else if (among(kFourLegged, key)) needed = {"head", "body", "leg1", "leg2", "leg3", "leg4"};
        else if (among(kFourNamed, key)) needed = {"head", "body", "front_left_leg", "front_right_leg", "back_left_leg", "back_right_leg"};
        for (auto const* part : needed)
            if (lacks(part)) return std::string("it leaves ") + part + " to Java's own model";
        if (biped && lacks("arms") && (lacks("right_arm") || lacks("left_arm"))) return "it leaves the arms to Java's own model";
        return drawn("root") ? "" : "it has no boxes";
    }

    // The bones as Bedrock geometry. main: the model whose animation moves these bones; the ones
    // both have are put where that one has them.
    Json geometry(std::string const& identifier, Model const& main, std::set<std::string> const& moving, double textureHeight = 0) const {
        Json                       out = Json::array();
        std::map<std::string, Vec> shift;
        for (auto const& id : order) {
            Bone const& b = bones.at(id);
            Vec         d = b.parent.empty() ? Vec{} : shift[b.parent];
            if (auto it = main.bones.find(id); it != main.bones.end())
                for (int i = 0; i < 3; ++i) d[i] = it->second.pivot[i] - b.pivot[i];
            shift[id] = d;
            Json o{{"name", "j_" + id}, {"pivot", list({tidy(b.pivot[0] + d[0]), tidy(b.pivot[1] + d[1]), tidy(b.pivot[2] + d[2])})}};
            if (!b.parent.empty()) o["parent"] = "j_" + b.parent;
            Vec rot = b.rot;
            for (int i = 0; i < 3; ++i)
                if (moving.contains(id + "." + std::string(kChannels[3 + i]))) rot[i] = 0;
            if (rot != Vec{}) o["rotation"] = list(rot);
            if (!b.cubes.empty()) {
                o["cubes"] = b.cubes;
                for (auto& c : o["cubes"])
                    for (size_t i = 0; i < 3; ++i) c["origin"][i] = tidy(c["origin"][i].get<double>() + d[i]);
            }
            out.push_back(std::move(o));
        }
        if (biped)
            for (auto const& s : kSlots) {
                Vec pivot = s.pivot;
                for (auto const& a : kSmallArmor)
                    if (small && std::string_view(a.name) == s.name) pivot = a.pivot;
                if (tiny) pivot = babyPivot(s);
                if (bones.contains(s.part)) out.push_back({{"name", s.name}, {"parent", std::string("j_") + s.part}, {"pivot", list(pivot)}});
            }
        return {{"description",
                 {{"identifier", identifier}, {"texture_width", width}, {"texture_height", textureHeight ? textureHeight : height}, {"visible_bounds_width", 6}, {"visible_bounds_height", 6}, {"visible_bounds_offset", {0, 1.5, 0}}}},
                {"bones", std::move(out)}};
    }

private:
    // A baby's armour bones and hands.
    Vec babyPivot(Slot const& s) const {
        std::string_view const part = s.part, name = s.name;
        if (name == "rightItem" || name == "leftItem")
            for (auto const& [mobs, hand] : kBabyHands)
                if (mobs.empty() || among(mobs, key)) return {name == "leftItem" ? -hand[0] : hand[0], hand[1], hand[2]};
        for (auto const& a : kSmallArmor) {
            std::string_view const n = a.name;
            if (n == part || (part == "right_arm" && n == "rightArm") || (part == "left_arm" && n == "leftArm") || (part == "right_leg" && n == "rightLeg")
                || (part == "left_leg" && n == "leftLeg"))
                return a.pivot;
        }
        return s.pivot;
    }

    // A pack may draw the head in the hat and leave the head itself empty and without a place: it
    // is where the hat is (a villager's hat sits 4 above its head's place).
    void seatHead(std::vector<Json>& models) const {
        Json *head = nullptr, *hat = nullptr;
        for (auto& m : models) {
            if (text(m, "part") == "head") head = &m;
            if (text(m, "part") == "headwear") hat = &m;
        }
        if (!head || !hat || vec(*head, "translate") != Vec{} || head->contains("boxes")) return;
        Vec at = vec(*hat, "translate");
        if (key == "villager") at[1] += 4;
        (*head)["translate"] = list(at);
    }

    void add(std::string const& id, std::string const& parent, Vec const& pivot, Vec const& rot, Vec const& rest) {
        Bone b;
        b.id = id, b.parent = parent, b.pivot = pivot, b.rest = b.start = rest;
        b.rot = {-rot[0], -rot[1], rot[2]};
        if (bones.emplace(id, std::move(b)).second) order.push_back(id);
    }

    void collect(Json const& m) {
        auto it = m.find("animations");
        if (it == m.end() || !it->is_array()) return;
        for (auto const& group : *it)
            if (group.is_object())
                for (auto const& [target, e] : group.items()) {
                    if (e.is_string()) maths.emplace_back(target, e.get<std::string>());
                    else if (e.is_boolean()) maths.emplace_back(target, e.get<bool>() ? "1" : "0");
                    else if (e.is_number()) maths.emplace_back(target, number(e.get<double>()));
                }
    }

    void place(Json const& m, Baby const& baby) {
        std::string const part = text(m, "part");
        Vec               shift{};
        std::string       parent = "root";
        if (part != "root") {
            Vec const t   = vec(m, "translate");
            Vec const own = {t[0], -t[1], -t[2]}; // Bedrock's place of it (y up)
            Vec       rest{t[0], 24 + t[1], -t[2]}, pivot = own;
            auto      within = [&](std::string const& id) {
                Vec const& p = bones.at(id).pivot;
                parent       = id;
                rest         = {own[0] - p[0], p[1] - own[1], own[2] - p[2]};
            };
            auto const* n = nestOf(part);
            if (n && bones.contains(n->in) && (biped || !n->placed || part == "nose")) {
                within(n->in);
                if (n->placed && biped && (!tiny || t == Vec{})) { // (a baby's are where the .jem has them)
                    Vec const& p = bones.at(n->in).pivot;
                    rest         = n->at;
                    pivot        = {p[0] + n->at[0], p[1] - n->at[1], p[2] + n->at[2]};
                }
            } else if (auto it = kBiped.find(part); biped && !tiny && it != kBiped.end()) {
                rest  = it->second;
                pivot = {rest[0], 24 - rest[1], rest[2]};
            }
            for (auto const& i : kInside)
                if (key == i[0] && part == i[1] && bones.contains(i[2])) within(i[2]);
            for (auto const& o : kOffsets)
                if (key == o.jem && part == o.part) rest[1] += o.y;
            if (tiny && key == "axolotl" && parent == "root") rest[1] -= 24; // its parts go by a root on the ground
            for (int i = 0; i < 3; ++i) shift[i] = pivot[i] - own[i];
            if (!bones.contains(part)) {
                add(part, parent, pivot, vec(m, "rotate"), rest);
                Bone& b = bones[part];
                b.part  = true;
                if (baby.kind == Baby::Parts && !tiny && parent == "root") {
                    bool const head = part == "head" || part == "neck";
                    b.size          = head ? baby.head : baby.body;
                    b.start         = {rest[0] * b.size, (rest[1] + (head ? baby.headY : baby.bodyY)) * b.size, (rest[2] + (head ? baby.headZ : 0)) * b.size};
                    b.moved         = true;
                }
                boxes(b, m, {}, shift);
            }
            parent = part;
        }
        children(m, parent, {}, shift);
    }

    void children(Json const& m, std::string const& parent, Vec const& at, Vec const& shift) {
        if (auto it = m.find("submodels"); it != m.end() && it->is_array())
            for (auto const& s : *it) sub(s, parent, at, shift);
        if (auto it = m.find("submodel"); it != m.end()) sub(*it, parent, at, shift);
    }

    void sub(Json const& m, std::string const& parent, Vec const& origin, Vec const& shift) {
        if (!m.is_object() || order.size() > 1000) return;
        Vec const t  = vec(m, "translate");
        Vec const up = {t[0] + origin[0], t[1] + origin[1], t[2] + origin[2]};
        auto      id = text(m, "id");
        if (id.empty()) id = "anon" + std::to_string(order.size());
        for (auto& c : id)
            if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
        if (bones.contains(id)) id += "__" + std::to_string(order.size());
        add(id, parent, {-up[0] + shift[0], up[1] + shift[1], up[2] + shift[2]}, vec(m, "rotate"), {-t[0], -t[1], t[2]});
        boxes(bones[id], m, up, shift);
        children(m, id, up, shift);
    }

    static void boxes(Bone& b, Json const& m, Vec const& at, Vec const& shift) {
        auto it = m.find("boxes");
        if (it == m.end() || !it->is_array()) return;
        for (auto const& x : *it) {
            auto c = x.find("coordinates");
            if (c == x.end() || !c->is_array() || c->size() < 6) continue;
            double v[6];
            for (size_t i = 0; i < 6; ++i) v[i] = (*c)[i].is_number() ? (*c)[i].get<double>() : 0;
            Json q{{"origin", list({tidy(-(v[0] + at[0] + v[3]) + shift[0]), tidy(v[1] + at[1] + shift[1]), tidy(v[2] + at[2] + shift[2])})}, {"size", list({v[3], v[4], v[5]})}};
            if (auto s = x.find("sizeAdd"); s != x.end() && s->is_number() && s->get<double>() != 0) q["inflate"] = *s;
            if (auto u = x.find("textureOffset"); u != x.end()) {
                q["uv"] = *u;
                if (text(m, "mirrorTexture").find('u') != std::string::npos) q["mirror"] = true;
            } else {
                Json uv = Json::object();
                for (auto const& [from, to] : {std::pair{"uvNorth", "north"}, {"uvSouth", "south"}, {"uvEast", "east"}, {"uvWest", "west"}, {"uvUp", "up"}, {"uvDown", "down"}})
                    if (auto f = x.find(from); f != x.end() && f->is_array() && f->size() == 4) {
                        double u[4];
                        for (size_t i = 0; i < 4; ++i) u[i] = (*f)[i].is_number() ? (*f)[i].get<double>() : 0;
                        bool const flat = std::string_view(to) == "up" || std::string_view(to) == "down";
                        uv[to]          = flat ? Json{{"uv", {u[2], u[3]}}, {"uv_size", {u[0] - u[2], u[1] - u[3]}}} : Json{{"uv", {u[0], u[1]}}, {"uv_size", {u[2] - u[0], u[3] - u[1]}}};
                    }
                q["uv"] = std::move(uv);
            }
            b.cubes.push_back(std::move(q));
        }
    }

    bool drawn(std::string const& id) const {
        for (auto const& o : order) {
            Bone const& b = bones.at(o);
            if (b.cubes.empty()) continue;
            for (std::string at = o; !at.empty(); at = bones.at(at).parent)
                if (at == id) return true;
        }
        return false;
    }
    void usual() {
        std::set<std::string> set;
        for (auto const& [target, e] : maths) set.insert(target.substr(0, target.rfind('.')));
        std::vector<std::pair<std::string, std::string>> add;
        for (auto const& u : kUsual) {
            std::string const part = std::string(u.target).substr(0, std::string(u.target).rfind('.'));
            if (bones.contains(part) && !set.contains(part) && drawn(part)) add.emplace_back(u.target, u.maths);
        }
        maths.insert(maths.begin(), add.begin(), add.end());
        ownMaths += add.size();
    }
};

struct Script {
    std::vector<std::string> start;  // initialize
    std::vector<std::string> frame;  // pre_animation
    Json                     bones;  // of the animation
    std::set<std::string>    moving; // "bone.channel"
    std::set<std::string>    notes;
};

// The model's maths as Molang. prefix: of its variables ("v.j_").
Script script(Model const& m, std::string const& prefix, std::optional<double> child) {
    Script                             out;
    std::map<std::string, std::string> names; // pack's name -> variable
    std::set<std::string>              used, early, set, back, reads;
    auto var = [&](std::string const& n) -> std::string const& {
        auto it = names.find(n);
        if (it != names.end()) return it->second;
        std::string x = prefix;
        for (char c : n) x += std::isalnum(static_cast<unsigned char>(c)) ? char(std::tolower(static_cast<unsigned char>(c))) : '_';
        while (used.contains(x)) x += '_';
        used.insert(x);
        return names[n] = x;
    };
    // "tail:ear.rx", "this.rx" -> bone and channel; false when there is no such part.
    auto split = [&](std::string const& n, std::string& bone, std::string& channel) {
        auto const dot = n.rfind('.');
        if (dot == std::string::npos) return false;
        bone    = n.substr(0, dot);
        channel = n.substr(dot + 1);
        if (auto c = bone.rfind(':'); c != std::string::npos) bone = bone.substr(c + 1);
        if (bone == "this" || bone == "part") bone = "root";
        return channelOf(channel) >= 0 && m.bones.contains(bone);
    };
    Names const name = [&](std::string const& n) -> std::string {
        if (auto it = kParams.find(n); it != kParams.end()) return it->second;
        std::string v;
        if (n.starts_with("var.")) v = var(n.substr(4));
        else if (n.starts_with("varb.")) v = var("b_" + n.substr(5));
        else if (n.starts_with("render.")) return "0.0";
        else if (std::string b, c; split(n, b, c)) v = var(b + "__" + c);
        else {
            out.notes.insert("unknown name " + n);
            return "0.0";
        }
        reads.insert(v);
        return v;
    };
    std::vector<std::string> lines;
    for (auto const& [target, maths] : m.maths) {
        if (target.starts_with("render.")) continue;
        std::string value;
        reads.clear();
        try {
            value = toMolang(*parseExpr(maths), name, child);
        } catch (std::exception const& e) {
            out.notes.insert(target + ": " + e.what());
            continue;
        }
        auto const now = reads;
        for (auto const& r : now)
            if (!set.contains(r)) early.insert(r);
        std::string b, c;
        if (target.starts_with("var")) lines.push_back(name(target) + "=" + value + ";");
        else if (split(target, b, c)) {
            std::string const v = var(b + "__" + c);
            // Java puts its own parts back before each frame: one read before it is set starts there.
            if (m.bones.at(b).part && early.contains(v) && !set.contains(v)) back.insert(b + "__" + c);
            set.insert(v);
            lines.push_back(v + "=" + value + ";");
            out.moving.insert(b + "." + c);
        } else out.notes.insert("no part for " + target);
    }
    for (auto const& id : m.order)
        if (m.bones.at(id).moved)
            for (int i = 0; i < 9; ++i)
                if (i < 3 || i > 5) out.moving.insert(id + "." + std::string(kChannels[i])), var(id + "__" + std::string(kChannels[i]));
    auto rest = [&](Bone const& b, int channel) {
        if (channel < 3) return b.start[channel];
        if (channel < 6) return b.rot[channel - 3] / kDegrees;
        return channel < 9 ? b.size : 1.0;
    };
    auto restOf = [&](std::string const& n) { // "head__rx"
        auto const at = n.rfind("__");
        if (at == std::string::npos) return 0.0;
        int const  c  = channelOf(n.substr(at + 2));
        auto const it = m.bones.find(n.substr(0, at));
        return c >= 0 && it != m.bones.end() ? rest(it->second, c) : 0.0;
    };
    for (auto const& [n, v] : names) out.start.push_back(v + "=" + number(restOf(n)) + ";");
    std::vector<std::string> first;
    for (auto const& n : back) first.push_back(names[n] + "=" + number(restOf(n)) + ";");
    lines.insert(lines.begin(), first.begin(), first.end());
    out.frame = std::move(lines);
    out.bones = Json::object();
    for (auto const& id : m.order) {
        Bone const& b   = m.bones.at(id);
        auto        has = [&](int c) { return out.moving.contains(id + "." + std::string(kChannels[c])); };
        auto        v   = [&](int c) { return var(id + "__" + std::string(kChannels[c])); };
        auto        any = [&](int from, int to) {
            for (int c = from; c < to; ++c)
                if (has(c)) return true;
            return false;
        };
        Json o = Json::object();
        if (any(3, 6)) {
            Json r = Json::array();
            for (int c = 3; c < 6; ++c) has(c) ? r.push_back(v(c) + "*57.29577951") : r.push_back(0.0);
            o["rotation"] = std::move(r);
        }
        if (any(0, 3)) {
            Json p = Json::array();
            for (int c = 0; c < 3; ++c) has(c) ? p.push_back((c == 1 ? "-(" : "(") + v(c) + "-(" + number(b.rest[c]) + "))") : p.push_back(0.0);
            o["position"] = std::move(p);
        }
        if (any(6, 10)) {
            std::string const shown = has(9) ? "(" + v(9) + "?1.0:0.0)*" : "";
            Json              s     = Json::array();
            for (int c = 6; c < 9; ++c) s.push_back(shown + (!has(c) ? "1.0" : b.given == 1 ? v(c) : "(" + v(c) + "/" + number(b.given) + ")"));
            o["scale"] = std::move(s);
        }
        if (!o.empty()) out.bones["j_" + id] = std::move(o);
    }
    if (m.small)
        for (auto const& a : kSmallArmor) out.bones[a.name] = {{"position", list(a.move)}, {"scale", list(a.size)}};
    return out;
}

// ---- pictures ------------------------------------------------------------------------------------------------------

// Bedrock draws a sheep and its wool from one picture (the wool below), and dyes it where the
// picture is opaque; Java has a picture for each.
std::optional<std::string> sheepTexture(Source const& source, Read const& vanilla) {
    auto const tga  = vanilla("textures/entity/sheep/sheep.tga");
    auto const game = tga ? decodeTga(*tga) : std::nullopt;
    if (!game || game->width != 64 || game->height != 64) return std::nullopt;
    std::optional<java::Image> skin, wool;
    if (auto t = source.texture("sheep/sheep")) skin = java::decodePng(*t);
    for (char const* n : {"sheep/sheep_wool", "sheep/sheep_fur"})
        if (auto t = source.texture(n); t && !wool) wool = java::decodePng(*t);
    int scale = 1;
    for (auto const* i : {&skin, &wool})
        if (*i) {
            if ((*i)->width % 64 || (*i)->height * 2 != (*i)->width) return std::nullopt;
            scale = std::max(scale, (*i)->width / 64);
        }
    java::Image out;
    out.width = out.height = 64 * scale;
    out.pixels.resize(size_t(out.width) * size_t(out.height));
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            uint32_t const old  = game->at(x / scale, y / scale);
            bool const     body = y < 32 * scale;
            auto const&    from = body ? skin : wool;
            uint32_t       p    = old;
            if (from) {
                int const s = 64 * scale / from->width;
                p           = from->at(x / s, (body ? y : y - 32 * scale) / s);
                bool const seen = (p >> 24) >= 128;
                p = (p & 0xFFFFFFu) | (!seen ? 0u : !body || (old >> 24) == 255 ? 255u : 3u) << 24;
            }
            out.pixels[size_t(y) * size_t(out.width) + size_t(x)] = p;
        }
    return java::encodePng(out);
}

// Bedrock's baby sheep wears its wool in the same picture, dyed where that is opaque: the pack's
// skin goes round it.
std::optional<std::string> babySheepTexture(Source const& source, Read const& vanilla) {
    auto const skinFile = source.texture("sheep/sheep_baby");
    auto       skin     = skinFile ? java::decodePng(*skinFile) : std::nullopt;
    if (!skin || skin->width < 32 || skin->height < 32 || skin->height % 32) return std::nullopt;
    std::optional<java::Image> game, wool;
    if (auto t = vanilla("textures/entity/sheep/sheep_baby.tga")) game = decodeTga(*t);
    else if (auto p = vanilla("textures/entity/sheep/sheep_baby.png")) game = java::decodePng(*p);
    if (!game || game->width != 32 || game->height != 32) return std::nullopt;
    if (auto t = source.texture("sheep/sheep_wool_baby")) wool = java::decodePng(*t);
    int const s = skin->height / 32;
    for (int y = 0; y < skin->height; ++y)
        for (int x = 0; x < skin->width; ++x) {
            uint32_t&      p   = skin->pixels[size_t(y) * size_t(skin->width) + size_t(x)];
            uint32_t const old = x / s < 32 ? game->at(x / s, y / s) : 0;
            uint32_t       top = (old >> 24) == 255 ? old : 0;
            if (wool && wool->height % 32 == 0 && wool->height && x / s < wool->width * 32 / wool->height) {
                uint32_t const w = wool->at(x * wool->height / skin->height, y * wool->height / skin->height);
                if ((w >> 24) >= 128) top = w | 0xFF000000u;
            }
            p = top ? top : (p & 0xFFFFFFu) | ((p >> 24) >= 128 ? 3u << 24 : 0u);
        }
    return java::encodePng(*skin);
}

// Java 26.1 puts the mob first in its pictures' names (cow/temperate_cow is cow/cow_temperate) and
// every one of them in a folder.
std::string renamed(std::string const& file) {
    auto const at = file.find('/');
    if (at == std::string::npos) return file + "/" + file;
    std::string const mob = file.substr(0, at), name = file.substr(at + 1);
    if (mob == "turtle") return "turtle/turtle";
    if (mob == "cat") return "cat/cat_" + name;
    if (name.ends_with("_" + mob)) return mob + "/" + mob + "_" + name.substr(0, name.size() - mob.size() - 1);
    return file;
}

// ---- the entity ----------------------------------------------------------------------------------------------------

// Statements in pieces the game reads well, each only for its kind of mob.
void append(Json& to, std::vector<std::string> const& lines, std::string const& when) {
    std::string piece;
    auto        flush = [&] {
        if (!piece.empty()) to.push_back(when.empty() ? piece : when + "?{" + piece + "};");
        piece.clear();
    };
    for (auto const& l : lines) {
        if (piece.size() + l.size() > 6000) flush();
        piece += l;
    }
    flush();
}

std::string dump(Json const& j) { return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace); }

void convertMob(Mob const& mob, Source const& source, Read const& vanilla, Converted& out) {
    std::string const                  name   = mob.name;
    auto const                         models = pairs(mob.models);
    std::map<std::string, std::string> files;
    if (!source.has(models[0].second)) return;
    std::string const path = std::string("entity/") + mob.file + ".entity.json";
    auto const        base = vanilla(path);
    if (!base) throw std::runtime_error("the game has no " + path);
    Json doc = Json::parse(*base, nullptr, false, true);
    if (!doc.is_object() || !doc.contains("minecraft:client_entity")) throw std::runtime_error("cannot read the game's " + path);
    Json& e = doc["minecraft:client_entity"]["description"];
    // Older files have no scripts of this kind.
    {
        auto const v = split(text(doc, "format_version"), '.');
        if (v.size() < 2 || (std::atoi(v[0].c_str()) == 1 && std::atoi(v[1].c_str()) < 10)) doc["format_version"] = "1.10.0";
    }

    std::string const babyJem  = source.has(models[0].second + "_baby") ? models[0].second + "_baby" : models[0].second;
    bool const        hasBaby  = mob.baby.kind != Baby::None && e["geometry"].contains("baby");
    bool const        ownBaby  = hasBaby && (mob.baby.kind == Baby::Parts || babyJem != models[0].second); // maths of its own
    std::string const geometry = "geometry.tessera." + name + ".", animation = "animation.tessera." + name;

    Model const  main(source, models[0].second);
    // A baby far smaller than the grown mob is one of Java 26.1's, with a model and picture of its
    // own; before, it was the grown mob's made smaller by the game (packs draw it as large).
    bool const ownSize = hasBaby && babyJem != models[0].second && Model(source, babyJem).volume() < .6 * main.volume();
    if (auto const why = main.missing(); !why.empty()) throw std::runtime_error(models[0].second + ".jem: " + why);
    if (main.maths.size() <= main.ownMaths && main.ownMaths == 0) throw std::runtime_error("no motion in the pack and none known for it");
    Script const grown = script(main, "v.j_", hasBaby && !ownBaby ? std::nullopt : std::optional<double>(0.0));
    for (auto const& n : grown.notes) out.notes.push_back(name + ": " + n);
    Json                  shapes = Json::array();
    std::set<std::string> left; // looks the pack has no model for: the game's
    bool const            sheep = name == "sheep";
    // A sheep's wool over its body, from the lower half of the picture.
    auto dress = [&](Json& shape, Model const& body, std::set<std::string> const& moving) {
        if (!sheep || !source.has("sheep_wool")) return;
        Json wool = Model(source, "sheep_wool").geometry("", body, moving);
        for (auto& bone : wool["bones"]) {
            if (!bone.contains("cubes")) continue;
            for (auto& c : bone["cubes"]) {
                if (c["uv"].is_array()) c["uv"][1] = c["uv"][1].get<double>() + 32;
                else
                    for (auto& f : c["uv"]) f["uv"][1] = f["uv"][1].get<double>() + 32;
                for (auto& to : shape["bones"])
                    if (to["name"] == bone["name"]) {
                        if (!to.contains("cubes")) to["cubes"] = Json::array();
                        to["cubes"].push_back(c);
                    }
            }
        }
    };
    for (auto const& [key, jem] : models) {
        if (!source.has(jem)) {
            left.insert(key);
            continue;
        }
        Model const m(source, jem);
        if (!m.missing().empty()) {
            left.insert(key);
            continue;
        }
        Json        g = m.geometry(geometry + key, main, grown.moving, sheep ? 64 : 0);
        if (key == "default") dress(g, main, grown.moving);
        shapes.push_back(std::move(g));
        e["geometry"][key] = geometry + key;
    }
    Json   animations = {{animation, {{"loop", true}, {"bones", grown.bones}}}};
    Script young;
    if (hasBaby) {
        Model const m(source, babyJem, mob.baby, ownSize);
        if (auto const why = m.missing(); !why.empty()) throw std::runtime_error(babyJem + ".jem: " + why);
        if (ownBaby) {
            young                          = script(m, "v.k_", 1.0);
            animations[animation + ".baby"] = {{"loop", true}, {"bones", young.bones}};
            for (auto const& n : young.notes) out.notes.push_back(name + " (baby): " + n);
        }
        Json g = m.geometry(geometry + "baby", m, ownBaby ? young.moving : grown.moving, sheep && !ownSize ? 64 : 0);
        if (!ownSize) dress(g, m, young.moving);
        shapes.push_back(std::move(g));
        e["geometry"]["baby"] = geometry + "baby";
    }

    // Pictures: the pack's where it has them. A baby wears the grown mob's (its model is made for it).
    auto picture = [&](std::string const& key, std::string const& file, std::string const& png) {
        std::string const to  = "textures/tessera_mobs/" + file;
        files[to + ".png"]    = png;
        e["textures"][key]    = to;
    };
    for (auto const& [key, file] : pairs(mob.textures)) {
        if (left.contains(key)) continue;
        auto png = source.texture(file);
        if (!png) // before 1.21.5: cow/cow.png, chicken.png
            if (auto const at = file.find("/temperate_"); at != std::string::npos) {
                png = source.texture(file.substr(0, at + 1) + file.substr(at + 11));
                if (!png) png = source.texture(file.substr(at + 11));
            }
        if (!png) png = source.texture(renamed(file));
        if (png) picture(key, file, *png);
    }
    if (sheep) {
        if (auto png = sheepTexture(source, vanilla)) picture("default", "sheep/sheep", *png);
    }
    if (ownSize) { // what the pack has no picture for keeps the game's, which is laid out alike
        std::string all = mob.textures;
        for (auto const& [who, more] : kBabyTextures)
            if (name == who) all += std::string(",") + more;
        for (auto const& [key, file] : pairs(all)) {
            std::string const to = e["textures"].contains("baby_" + key) ? "baby_" + key : key == "default" ? "baby" : "";
            if (to.empty() || !e["textures"].contains(to)) continue;
            auto png = source.texture(renamed(file) + "_baby");
            if (!png) png = source.texture(file + "_baby");
            if (png) picture(to, file + "_baby", *png);
        }
        if (sheep)
            if (auto png = babySheepTexture(source, vanilla)) picture("baby", "sheep/sheep_baby", *png);
    } else if (hasBaby) {
        Json& t = e["textures"];
        for (auto& [key, value] : t.items()) {
            std::string grownKey = key;
            if (auto const at = key.find("baby_"); at != std::string::npos) grownKey.erase(at, 5);
            else if (key == "baby") grownKey = "default";
            else continue;
            if (t.contains(grownKey)) value = t[grownKey];
        }
    }
    if (*mob.material)
        for (auto& [k, v] : e["materials"].items()) v = mob.material;

    Json& scripts = e["scripts"];
    if (!scripts.is_object()) scripts = Json::object();
    // Size: Bedrock's file undoes the baby's own size for its new baby models; Java's babies are
    // the grown mob's model made smaller.
    {
        std::string const was = scripts.contains("scale") && scripts["scale"].is_string() ? scripts["scale"].get<std::string>() : std::string("1.0");
        auto const        q = was.find('?'), c = was.rfind(':');
        if (name == "ghast") scripts["scale"] = "4.5";
        else if (hasBaby && !ownSize && q != std::string::npos && c != std::string::npos && c > q) {
            std::string const small = was.substr(q + 1, c - q - 1), large = was.substr(c + 1);
            double const      by = mob.baby.kind == Baby::Whole ? mob.baby.body : 1.0;
            scripts["scale"] = "query.is_baby ? (" + small + ")*" + number(by) + "*" + (mob.grown ? number(mob.grown) : "(" + large + ")") + " : " + large;
        }
    }
    auto listOf = [&](char const* key) -> Json& {
        Json& l = scripts[key];
        if (l.is_string()) l = Json::array({l});
        if (!l.is_array()) l = Json::array();
        return l;
    };
    bool const hadAnimate = scripts.contains("animate");
    Json&      start      = listOf("initialize");
    start.push_back("v.tessera_seed=math.random(0.0,1.0);");
    append(start, grown.start, "");
    append(start, young.start, "");
    Json& frame = listOf("pre_animation");
    append(frame, grown.frame, ownBaby ? "!q.is_baby" : "");
    append(frame, young.frame, "q.is_baby");

    if (!e["animations"].is_object()) e["animations"] = Json::object();
    Json& animate = listOf("animate");
    if (e.contains("animation_controllers")) { // the older way of saying "animate"
        Json const old = e["animation_controllers"];
        e.erase("animation_controllers");
        if (!hadAnimate)
            for (auto const& c : old) {
                if (c.is_string()) e["animations"][c.get<std::string>() + "_c"] = c, animate.push_back(c.get<std::string>() + "_c");
                else if (c.is_object())
                    for (auto const& [k, v] : c.items()) e["animations"][k + "_c"] = v, animate.push_back(k + "_c");
            }
    }
    if (main.biped) animate = Json::array(); // the game's poses are for its own model, whose bone names these share
    e["animations"]["tessera"] = animation;
    if (ownBaby) {
        e["animations"]["tessera_baby"] = animation + ".baby";
        animate.push_back({{"tessera", "!q.is_baby"}});
        animate.push_back({{"tessera_baby", "q.is_baby"}});
    } else animate.push_back("tessera");

    // A saddle: a model of its own over the mob, moved by the same animation.
    if (auto const layer = split(mob.layer, '|'); layer.size() == 4 && source.has(layer[1]))
        if (auto const png = source.texture(layer[2])) {
            Model const m(source, layer[1]);
            shapes.push_back(m.geometry(geometry + layer[0], main, grown.moving));
            std::string const key = "tessera_" + layer[0], controller = "controller.render.tessera." + name + "." + layer[0];
            e["geometry"][key] = geometry + layer[0];
            picture(key, layer[2], *png);
            e["materials"][key] = "entity_alphatest";
            e["render_controllers"].push_back({{controller, layer[3] + (hasBaby ? " && !q.is_baby" : "")}});
            files["render_controllers/tessera_" + name + ".render_controllers.json"] =
                dump({{"format_version", "1.8.0"},
                      {"render_controllers", {{controller, {{"rebuild_animation_matrices", true}, {"geometry", "Geometry." + key}, {"materials", Json::array({{{"*", "Material." + key}}})}, {"textures", Json::array({"Texture." + key})}}}}}});
        }

    files[path]                                                 = dump(doc);
    files["models/entity/tessera_" + name + ".geo.json"]        = dump({{"format_version", "1.16.0"}, {"minecraft:geometry", shapes}});
    files["animations/tessera_" + name + ".animation.json"]     = dump({{"format_version", "1.8.0"}, {"animations", animations}});
    for (auto& [k, v] : files) out.files[k] = std::move(v);
    out.mobs.push_back(name);
}

} // namespace

// Bedrock's few .tga files (24 or 32 bits a pixel, plain or run-length packed).
std::optional<java::Image> decodeTga(std::string const& s) {
    if (s.size() < 18) return std::nullopt;
    auto     at   = [&](size_t i) { return uint32_t(uint8_t(s[i])); };
    uint32_t type = at(2), w = at(12) | at(13) << 8, h = at(14) | at(15) << 8, bits = at(16);
    if ((type != 2 && type != 10) || (bits != 24 && bits != 32) || !w || !h || w > 8192 || h > 8192 || at(1)) return std::nullopt;
    java::Image img;
    img.width = int(w), img.height = int(h);
    img.pixels.resize(size_t(w) * h);
    size_t const n = bits / 8;
    size_t       p = 18 + at(0), i = 0;
    auto         pixel = [&](size_t q) { return at(q + 2) | at(q + 1) << 8 | at(q) << 16 | (n == 4 ? at(q + 3) : 255u) << 24; };
    while (i < img.pixels.size()) {
        size_t run = 1;
        bool   same = false;
        if (type == 10) {
            if (p >= s.size()) return std::nullopt;
            same = at(p) & 128;
            run  = (at(p++) & 127) + 1;
        }
        for (size_t k = 0; k < run && i < img.pixels.size(); ++k, ++i) {
            if (p + n > s.size()) return std::nullopt;
            size_t const y = (at(17) & 32) ? i / w : h - 1 - i / w;
            img.pixels[y * w + i % w] = pixel(p);
            if (!same || k + 1 == run) p += n;
        }
    }
    return img;
}

std::vector<std::string> sheepFiles(std::string const& bedrock) {
    std::vector<std::string> out;
    auto const add = [&](std::initializer_list<char const*> names) {
        for (auto const* n : names) out.push_back(std::string(kTextures) + "sheep/" + n + ".png");
    };
    if (bedrock == "textures/entity/sheep/sheep") add({"sheep", "sheep_wool", "sheep_fur"});
    if (bedrock == "textures/entity/sheep/sheep_baby") add({"sheep_baby", "sheep_wool_baby"});
    return out;
}

std::optional<std::string> sheepPicture(std::string const& bedrock, java::Assets const& packs, Read const& vanilla) {
    bool any = false;
    for (auto const& file : sheepFiles(bedrock)) any |= packs.read(file).has_value();
    if (!any) return std::nullopt;
    return bedrock.ends_with("_baby") ? babySheepTexture(Source(packs), vanilla) : sheepTexture(Source(packs), vanilla);
}

bool hasModels(java::Assets const& packs) {
    for (auto f : kFolders)
        for (auto const& n : packs.list(std::string(f)))
            if (n.ends_with(".jem")) return true;
    return false;
}

Converted convert(java::Assets const& packs, Read const& vanilla) {
    Converted out;
    if (!hasModels(packs)) return out;
    Source const source(packs);
    for (auto const& mob : kMobs) {
        try {
            convertMob(mob, source, vanilla, out);
        } catch (std::exception const& e) {
            out.notes.push_back(std::string(mob.name) + ": left as the game's (" + e.what() + ")");
        }
    }
    return out;
}

} // namespace tessera::entity
