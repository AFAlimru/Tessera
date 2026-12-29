#include "core/java/PackCheck.h"
#include "core/java/BakeJson.h"
#include "core/java/BakeModel.h"

#include <algorithm>
#include <map>
#include <string_view>
#include <vector>

namespace tessera::java {
namespace {
using namespace baking;
constexpr std::string_view kRoot = "assets/minecraft/";

struct Stopped {};

class Checker {
public:
    Checker(Assets const& pack, PackCheckOptions const& options, std::stop_token stop) : mPack(pack), mOpt(options), mStop(std::move(stop)) {}

    PackCheck run() {
        for (auto const& path : mPack.list(std::string(kRoot))) mFiles.insert(path.substr(kRoot.size()));
        auto const any = [&](std::string const& prefix) {
            auto const it = mFiles.lower_bound(prefix);
            return it != mFiles.end() && it->starts_with(prefix);
        };
        mOut.oldLayout = (any("textures/blocks/") || any("textures/items/")) && !any("textures/block/") && !any("textures/item/");
        if (!mOut.oldLayout) { // else everything is missing: said once
            blocks();
            items();
        }
        return std::move(mOut);
    }

private:
    void step() const {
        if (mStop.stop_requested()) throw Stopped{};
    }

    // Names of the files right under a folder, without their ending.
    std::vector<std::string> names(std::string const& dir) const {
        std::vector<std::string> out;
        for (auto it = mFiles.lower_bound(dir); it != mFiles.end() && it->starts_with(dir); ++it)
            if (it->ends_with(".json") && it->find('/', dir.size()) == std::string::npos)
                out.push_back(it->substr(dir.size(), it->size() - dir.size() - 5));
        return out;
    }

    std::optional<Json> own(std::string const& file) {
        auto j = parseJson(mPack.read(std::string(kRoot) + file));
        if (j && j->is_object()) return j;
        mOut.unreadable.insert(file);
        return std::nullopt;
    }

    void blocks() {
        for (auto const& name : names("blockstates/")) {
            step();
            if (mOpt.usesBlock && !mOpt.usesBlock(name)) continue;
            auto const j = own("blockstates/" + name + ".json");
            if (!j) continue;
            if (auto v = j->find("variants"); v != j->end() && v->is_object())
                for (auto const& [_, one] : v->items()) apply(one);
            if (auto m = j->find("multipart"); m != j->end() && m->is_array())
                for (auto const& part : *m)
                    if (part.is_object() && part.contains("apply")) apply(part["apply"]);
        }
    }

    // The first of several models is the one a single-look state shows; the others are random looks.
    void apply(Json const& value) {
        auto const one = [&](Json const& v) {
            if (v.is_object())
                if (auto m = v.find("model"); m != v.end() && m->is_string()) model(m->get<std::string>());
        };
        if (value.is_array()) {
            for (auto const& v : value) one(v);
        } else one(value);
    }

    void items() {
        std::set<std::string> known;
        for (auto const& path : listVanilla(mOpt.vanilla, std::string(kRoot) + "items/")) {
            std::string_view name = path;
            name.remove_prefix(kRoot.size() + 6);
            if (name.ends_with(".json")) known.emplace(name.substr(0, name.size() - 5));
        }
        for (auto const& name : names("items/")) {
            step();
            if (!known.contains(name)) continue; // a file of the author's own, which no item uses
            if (auto const j = own("items/" + name + ".json")) definition(*j);
        }
        for (auto const& name : known)
            if (!mFiles.contains("items/" + name + ".json") && mFiles.contains("models/item/" + name + ".json")) {
                step();
                model("item/" + name);
            }
    }

    void definition(Json const& j) {
        if (j.is_array()) {
            for (auto const& e : j) definition(e);
        } else if (j.is_object()) {
            for (auto const& [key, value] : j.items()) {
                if (key == "model" && value.is_string()) model(value.get<std::string>());
                else definition(value);
            }
        }
    }

    // A model a block or an item shows: it, its parents and the pictures it draws.
    void model(std::string const& ref) {
        if (foreign(ref)) return;
        std::string const name = stripNs(ref);
        if (name.empty() || name.starts_with("builtin/") || !mShown.insert(name).second) return;
        step();
        ModelPtr m;
        try {
            m = load(name);
        } catch (MissingModel const& e) {
            std::string const file = "models/" + e.name + ".json";
            if (!mOut.unreadable.contains(file)) mOut.models.insert(e.name);
            return;
        }
        if (m->elements) {
            for (auto const& element : *m->elements)
                for (auto const& [_, face] : element.faces) texture(*m, face.texture);
        } else {
            for (int layer = 0; m->textures.contains("layer" + std::to_string(layer)); ++layer) texture(*m, "#layer" + std::to_string(layer));
        }
    }

    ModelPtr load(std::string const& ref) {
        std::string const name = stripNs(ref);
        if (auto it = mModels.find(name); it != mModels.end()) {
            if (!it->second) throw MissingModel{name};
            return it->second;
        }
        mModels[name] = nullptr; // also what a parent that leads back here finds
        if (std::string const file = "models/" + name + ".json"; mFiles.contains(file)) (void)own(file);
        std::vector<std::string> problems;
        return mModels[name] = readNamedModel(mPack, mOpt.vanilla, name, [this](auto const& parent) { return load(parent); }, problems);
    }

    void texture(Model const& model, std::string const& ref) {
        auto const found = resolveRef(model, ref);
        if (!found || found->empty() || foreign(*found) || !mOpt.hasTexture) return;
        std::string const name = stripNs(*found);
        if (!mPictures.insert(name).second || mFiles.contains("textures/" + name + ".png")) return;
        if (mOpt.vanilla && mOpt.vanilla->stamp(std::string(kRoot) + "textures/" + name + ".png").value_or(0)) return;
        std::string const dir = name.starts_with("item/") ? "textures/items/" : "textures/blocks/"; // its Bedrock files
        for (auto const& bedrock : bedrockTextureNames(name))
            if (mPack.stamp(dir + bedrock + ".png").value_or(0) || mPack.stamp(dir + bedrock + ".tga").value_or(0)) return;
        if (!mOpt.hasTexture(name)) mOut.textures.insert(name);
    }

    static bool foreign(std::string const& ref) {
        auto const colon = ref.find(':');
        return colon != std::string::npos && ref.substr(0, colon) != "minecraft";
    }

    Assets const&                   mPack;
    PackCheckOptions const&         mOpt;
    std::stop_token                 mStop;
    PackCheck                       mOut;
    std::set<std::string>           mFiles; // under assets/minecraft/
    std::set<std::string>           mShown, mPictures;
    std::map<std::string, ModelPtr> mModels; // null: missing
};
} // namespace

std::optional<PackCheck> checkPack(Assets const& pack, PackCheckOptions const& options, std::stop_token stop) {
    try {
        return Checker(pack, options, std::move(stop)).run();
    } catch (Stopped const&) {
        return std::nullopt;
    }
}

} // namespace tessera::java
