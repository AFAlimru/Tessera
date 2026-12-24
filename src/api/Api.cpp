// C exports behind include/Tessera/Api.h.
#define TESSERA_BUILDING
#include "Tessera/Api.h"

#include "core/java/JavaPack.h"
#include "game/Ctm.h"
#include "game/Engine.h"
#include "game/Items.h"
#include "game/JavaPacks.h"
#include "game/Providers.h"
#include "game/WorldStates.h"

#include <algorithm>
#include <cstring>
#include <string_view>

#define TESSERA_EXPORT extern "C" __declspec(dllexport)

namespace {
tessera::StateValue makeInt(std::int64_t v) {
    tessera::StateValue s;
    s.kind = tessera::StateValue::Kind::Int;
    s.i    = v;
    return s;
}
} // namespace

TESSERA_EXPORT std::uint32_t tessera_api_version() { return TESSERA_API_VERSION; }

TESSERA_EXPORT bool tessera_set_state_int(int dim, int x, int y, int z, char const* key, std::int64_t value) {
    return key && tessera::game::world::push(dim, x, y, z, key, makeInt(value));
}

TESSERA_EXPORT bool tessera_set_state_bool(int dim, int x, int y, int z, char const* key, bool value) {
    if (!key) return false;
    tessera::StateValue s;
    s.kind = tessera::StateValue::Kind::Bool;
    s.i    = value;
    return tessera::game::world::push(dim, x, y, z, key, std::move(s));
}

TESSERA_EXPORT bool tessera_set_state_string(int dim, int x, int y, int z, char const* key, char const* value) {
    if (!key || !value) return false;
    tessera::StateValue s;
    s.kind = tessera::StateValue::Kind::String;
    s.s    = value;
    return tessera::game::world::push(dim, x, y, z, key, std::move(s));
}

TESSERA_EXPORT bool tessera_clear_state(int dim, int x, int y, int z, char const* key) {
    return key && tessera::game::world::clear(dim, x, y, z, key);
}

TESSERA_EXPORT bool tessera_register_provider(char const* key, tessera_provider_fn fn, void* user) {
    return key && fn && tessera::game::providers::add(key, reinterpret_cast<tessera::game::providers::Fn>(fn), user);
}

TESSERA_EXPORT bool tessera_unregister_provider(char const* key) {
    return key && tessera::game::providers::remove(key);
}

TESSERA_EXPORT int tessera_item_model(void const* stack, tessera_quad* out, int capacity) {
    if (!stack) return 0;
    auto const mesh = tessera::game::items::itemModel(*static_cast<ItemStack const*>(stack));
    if (!mesh) return 0;
    int const n = int(mesh->model.size());
    for (int i = 0; out && i < n && i < capacity; ++i) {
        auto const& q = mesh->model[size_t(i)];
        for (int k = 0; k < 12; ++k) out[i].pos[k] = q.pos[size_t(k)];
        for (int k = 0; k < 3; ++k) out[i].normal[k] = q.normal[size_t(k)];
        out[i].color = q.color;
    }
    return n;
}

TESSERA_EXPORT bool tessera_mark_dirty(int dim, int x, int y, int z) {
    tessera::game::world::requestRebuild(dim, x, y, z);
    return true;
}

TESSERA_EXPORT std::uint64_t tessera_revision() { return tessera::game::rulesRevision(); }

TESSERA_EXPORT int tessera_java_rules_json(char* out, int capacity) {
    std::string const text = tessera::game::javapacks::rulesJson();
    if (out && capacity > 0) {
        int const n = std::min(capacity - 1, int(text.size()));
        std::memcpy(out, text.data(), size_t(n));
        out[n] = '\0';
    }
    return int(text.size());
}

TESSERA_EXPORT int tessera_texture_png(char const* name, void* out, int capacity) {
    if (!name) return 0;
    std::string png = tessera::game::javapacks::texturePng(name);
    if (png.empty()) png = tessera::game::ctm::texturePng(name);
    if (out && capacity > 0) {
        int const n = std::min(capacity, int(png.size()));
        std::memcpy(out, png.data(), size_t(n));
    }
    return int(png.size());
}

TESSERA_EXPORT int tessera_ctm_texture_names(char* out, int capacity) {
    auto const        names = tessera::game::ctm::textureNames();
    std::string       text;
    for (auto const& name : names) {
        if (!text.empty()) text += '\n';
        text += name;
    }
    if (out && capacity > 0) {
        int const n = std::min(capacity, int(text.size()));
        std::memcpy(out, text.data(), size_t(n));
    }
    return int(text.size());
}

TESSERA_EXPORT int tessera_ctm_face(char const* block, char const* states, int face, unsigned neighbours, int x, int y,
                                    int z, int aboveSame, char* out, int capacity) {
    Block const* const found = block ? tessera::game::findBlock(block, states ? states : "") : nullptr;
    if (!found) return 0;
    std::string const texture =
        tessera::game::ctm::queryFace(*found, face, std::uint8_t(neighbours), x, y, z, aboveSame != 0);
    if (out && capacity > 0) {
        int const n = std::min(capacity, int(texture.size()));
        std::memcpy(out, texture.data(), size_t(n));
    }
    return int(texture.size());
}

TESSERA_EXPORT bool tessera_set_block_rules_suppressed(bool suppressed) {
    tessera::game::setBlockRulesSuppressed(suppressed);
    return true;
}

namespace {
void copyTextureName(char (&dst)[128], std::string const& name) {
    auto const n = std::min<size_t>(name.size(), 127);
    std::memcpy(dst, name.data(), n);
    dst[n] = '\0';
}
} // namespace

TESSERA_EXPORT int tessera_block_faces(char const* block, char const* states, tessera_face_visual* out,
                                       int capacity) {
    if (!block) return 0;
    tessera::game::BlockVisual visual;
    if (!tessera::game::resolveBlockVisual(block, states ? states : "", visual)) return 0;
    int const n = int(visual.faces.size());
    for (int i = 0; out && i < n && i < capacity; ++i) {
        auto const& f = visual.faces[size_t(i)];
        out[i]        = {};
        out[i].face   = f.face;
        out[i].tint   = f.tint;
        out[i].tintRgba = f.tintRgba;
        copyTextureName(out[i].texture, f.texture);
    }
    return n;
}

TESSERA_EXPORT int tessera_block_geometry(char const* block, char const* states, tessera_geo_visual* out,
                                          int capacity) {
    if (!block) return 0;
    tessera::game::BlockVisual visual;
    if (!tessera::game::resolveBlockVisual(block, states ? states : "", visual)) return 0;
    int const n = int(visual.geometry.size());
    for (int i = 0; out && i < n && i < capacity; ++i) {
        auto const& q = visual.geometry[size_t(i)];
        out[i]        = {};
        for (int k = 0; k < 12; ++k) out[i].pos[k] = q.pos[size_t(k)];
        for (int k = 0; k < 8; ++k) out[i].uv[k] = q.uv[size_t(k)];
        for (int k = 0; k < 3; ++k) out[i].normal[k] = q.normal[size_t(k)];
        out[i].tintRgba = q.tintRgba;
        out[i].dir      = q.dir;
        out[i].cull     = q.cull;
        out[i].tint     = q.tint;
        out[i].shade    = q.shade;
        out[i].cutout   = q.cutout;
        out[i].translucent = q.translucent;
        copyTextureName(out[i].texture, q.texture);
    }
    return n;
}
