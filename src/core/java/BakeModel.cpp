#include "core/java/BakeModel.h"

#include "core/java/BakeJson.h"
#include "core/java/JavaPack.h"

#include <algorithm>
#include <format>

namespace tessera::java::baking {
namespace {

void readDisplay(Model& m, Json const& j) {
    if (auto l = j.find("gui_light"); l != j.end() && l->is_string()) m.guiLight = l->get<std::string>();
    auto d = j.find("display");
    if (d == j.end() || !d->is_object()) return;
    for (auto const& [ctx, g] : d->items()) {
        if (!g.is_object()) continue;
        std::array<double, 9> t{0, 0, 0, 0, 0, 0, 1, 1, 1};
        auto read = [&](char const* key, size_t at) {
            auto v = g.find(key);
            if (v == g.end() || !v->is_array() || v->size() < 3) return;
            for (size_t i = 0; i < 3; ++i)
                if ((*v)[i].is_number()) t[at + i] = (*v)[i].get<double>();
        };
        read("rotation", 0);
        read("translation", 3);
        read("scale", 6);
        m.display[ctx] = t;
        if (ctx == "gui") m.gui = t;
        // As Java reads it: a file that says how the right hand holds it and not the left means both.
        if (ctx == "firstperson_righthand" && !d->contains("firstperson_lefthand")) m.display["firstperson_lefthand"] = t;
    }
}

std::string spriteOf(Json const& v) {
    if (v.is_object()) return v.value("sprite", std::string{});
    if (v.is_string()) return v.get<std::string>();
    return {};
}

P3 vec(Json const& v) {
    if (!v.is_array() || v.size() < 3) return {};
    return {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()};
}

Face parseFace(Json const& fc) {
    Face face;
    face.texture = spriteOf(fc.value("texture", Json("")));
    if (auto uv = fc.find("uv"); uv != fc.end() && uv->is_array() && uv->size() >= 4) {
        face.hasUv = true;
        for (int i = 0; i < 4; ++i) face.uv[i] = (*uv)[size_t(i)].get<double>();
    }
    face.rotation  = fc.value("rotation", 0);
    face.cullface  = fc.value("cullface", std::string{});
    face.tintindex = fc.value("tintindex", -1);
    return face;
}

std::vector<Element> parseElements(Json const& list) {
    std::vector<Element> out;
    out.reserve(list.size());
    for (auto const& e : list) {
        Element el;
        el.from  = vec(e.value("from", Json::array()));
        el.to    = vec(e.value("to", Json::array()));
        el.shade = e.value("shade", true);
        el.light = std::clamp(e.value("light_emission", 0), 0, 15);
        if (auto r = e.find("rotation"); r != e.end() && r->is_object()) {
            Turn t;
            if (r->contains("axis") || r->contains("angle")) {
                double const angle = r->value("angle", 0.0);
                auto const   ax    = r->value("axis", std::string("y"));
                (ax == "x" ? t.x : ax == "z" ? t.z : t.y) = angle;
            } else { // since 1.21.11: about several axes
                t.x = r->value("x", 0.0), t.y = r->value("y", 0.0), t.z = r->value("z", 0.0);
            }
            t.rescale = r->value("rescale", false);
            if (auto o = r->find("origin"); o != r->end()) t.origin = vec(*o);
            el.turn = t;
        }
        if (auto f = e.find("faces"); f != e.end() && f->is_object())
            for (auto const& [dir, fc] : f->items()) el.faces.emplace_back(dir, parseFace(fc));
        out.push_back(std::move(el));
    }
    return out;
}

// 子模型替换整个 elements，但只覆盖自己声明的贴图键和展示场景。
ModelPtr inherit(Json const& j, ModelPtr const& base) {
    auto model = base ? std::make_shared<Model>(*base) : std::make_shared<Model>();
    readDisplay(*model, j);
    if (auto t = j.find("textures"); t != j.end() && t->is_object())
        for (auto const& [k, v] : t->items()) model->textures[k] = TextureRef{spriteOf(v), v.is_string()};
    if (auto e = j.find("elements"); e != j.end() && e->is_array())
        model->elements = std::make_shared<std::vector<Element> const>(parseElements(*e));
    return model;
}

std::string parentOf(Json const& j) {
    auto const p = j.find("parent");
    if (p == j.end() || !p->is_string()) return {};
    std::string const n = stripNs(p->get<std::string>());
    return n.starts_with("builtin/") ? std::string{} : n;
}

} // namespace

std::string stripNs(std::string_view name) {
    if (name.starts_with("minecraft:")) name.remove_prefix(10);
    else if (name.starts_with(":")) name.remove_prefix(1);
    return std::string(name);
}

std::string assetFile(std::string_view folder, std::string_view name, std::string_view extension) {
    std::string_view space = "minecraft";
    if (auto const colon = name.find(':'); colon != name.npos) {
        if (colon) space = name.substr(0, colon);
        name.remove_prefix(colon + 1);
    }
    return std::format("assets/{}/{}/{}{}", space, folder, name, extension);
}

std::optional<std::string> resolveRef(Model const& m, std::string ref) {
    // Java 的面允许省略贴图键的 #，例如原版 heavy_core。
    if (!ref.starts_with("#") && m.textures.contains(ref)) ref.insert(ref.begin(), '#');
    constexpr int kMaxTextureRefs = 8; // 沿用烘焙器的贴图引用链上限
    for (int i = 0; i < kMaxTextureRefs; ++i) {
        if (!ref.starts_with("#")) return ref;
        auto it = m.textures.find(ref.substr(1));
        ref     = it == m.textures.end() ? std::string{} : it->second.value;
    }
    return std::nullopt;
}

ModelPtr readNamedModel(Assets const& pack, Assets const* vanilla, std::string const& name,
                        ParentLookup const& parent, std::vector<std::string>& problems) {
    try {
        auto const path = assetFile("models", name, ".json");
        auto j = parseJson(pack.read(path));
        bool const own = j && j->is_object() && j->contains("elements");
        if (!j && vanilla) j = parseJson(vanilla->read(path));
        if (!j || !j->is_object()) j = parseJson(builtinModel(name));
        if (!j || !j->is_object()) throw MissingModel{name};
        ModelPtr base;
        if (auto ref = parentOf(*j); !ref.empty()) {
            try {
                base = parent(ref);
            } catch (MissingModel const&) {
                // 有自带几何的具名模型即使找不到父模型也能绘制。
                if (!j->contains("elements")) throw;
                problems.push_back(std::format("{}: parent {} not found (ignored)", name, stripNs(ref)));
            }
        }
        auto model = inherit(*j, base);
        if (!own) return model;
        auto shaped       = std::make_shared<Model>(*model);
        shaped->packShape = true;
        return shaped;
    } catch (Json::exception const& e) { // 类型不对的字段只让这个模型不可用
        problems.push_back(std::format("{}: cannot be read ({})", name, e.what()));
        throw MissingModel{name};
    }
}

ModelPtr readIconFile(Assets const& pack, std::string const& path, ParentLookup const& parent) {
    auto j = parseJson(pack.read(path));
    if (!j || !j->is_object()) return nullptr;
    auto const ref = parentOf(*j);
    // 指定路径的 CIT 模型缺父级时由图标入口回退，不能按具名模型忽略。
    return inherit(*j, ref.empty() ? nullptr : parent(ref));
}

} // namespace tessera::java::baking
