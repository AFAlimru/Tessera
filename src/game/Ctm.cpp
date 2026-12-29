#include "game/StudioLink.h"
#include "game/Ctm.h"
#include "game/CtmTileIndex.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/JavaPacks.h"
#include "game/RenderSnapshot.h"

#include "core/Remap.h"
#include "core/Parallel.h"
#include "core/ctm/Ctm.h"
#include "core/java/JavaPack.h"

#include "ll/api/io/Logger.h"

#include "mc/client/renderer/Tessellator.h"
#include "mc/client/renderer/block/BlockGraphics.h"
#include "mc/client/renderer/texture/TextureUVCoordinateSet.h"
#include "mc/client/world/level/biome/biome_color_sampling/GrassTessellationPolicy.h"
#include "mc/deps/core/math/Color.h"
#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/minecraft_renderer/renderer/MeshData.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/CompoundTagVariant.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/biome/Biome.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockType.h"
#include "mc/world/level/block/registry/BlockTypeRegistry.h"
#include "mc/deps/core/string/HashedString.h"

#include <algorithm>
#include <optional>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <ranges>
#include <set>
#include <span>
#include <unordered_map>

namespace tessera::game::ctm {
namespace core = tessera::ctm;
namespace {

ll::io::Logger* gLog = nullptr;

constexpr std::string_view kCtmDir    = "assets/minecraft/optifine/ctm/";
constexpr std::string_view kSpriteDir = "textures/tessera_java/"; // served by JavaPacks' load hooks

uint64_t fnv(std::string_view s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

// Java files come from Tessera's own pack folder only.
std::optional<std::string> readPack(std::string const& path) { return folderpacks::current()->read(path); }

// Loaded rules waiting for the atlas (tile path -> atlas texture name).
struct Loaded {
    std::vector<core::Rule>            rules;
    std::map<std::string, std::string> tileNames;
    std::map<std::string, std::string> tilePngs; // atlas texture name -> PNG bytes
};
std::mutex              gLoadMutex;
std::shared_ptr<Loaded> gLoaded;

// ---------------------------------------------------------------------------
// Runtime (after resolve)
// ---------------------------------------------------------------------------
struct Live {
    core::Rule const*     rule = nullptr;
    std::vector<UvRect>   tiles;              // invalid rect: <skip>/<default>/missing
    std::vector<std::string> tileNames;       // same order as tiles
    std::set<std::string> blocks;             // matchBlocks, Bedrock names
    std::set<std::string> connectBlocks;      // overlay: neighbours that get drawn onto the face
    std::vector<UvRect>   connectTiles;
    // Java block states on matchBlocks / connectBlocks entries (Bedrock name -> entries); a
    // name listed without states is in the *Any set and matches in every state.
    std::map<std::string, std::vector<core::BlockMatch const*>> matchStates, connectStates;
    std::set<std::string>                                       matchAny, connectAny;
    bool                  overlay = false;
    core::BiomeFilter     biomes;
};

struct Snapshot {
    std::shared_ptr<Loaded const>                    loaded;
    std::vector<Live>                                live;
    TileIndex                                        byTile;
    std::unordered_map<std::string, std::vector<int>> byBlock; // Bedrock name -> rules
};
RenderSnapshot<Snapshot>        gSnap;
std::atomic<bool>               gActive{false};
std::atomic<bool>               gBiomeDiag{false}; // debug logging: log each biome name once
std::mutex                      gBiomeSeenMutex;
std::set<std::string>           gBiomeSeen;

UvRect rectOf(std::string const& name) {
    try {
        auto const set = BlockGraphics::getTextureUVCoordinateSet(name, 0, 0);
        UvRect     r{set._u0, set._v0, set._u1, set._v1};
        if (r.u0 > r.u1) std::swap(r.u0, r.u1);
        if (r.v0 > r.v1) std::swap(r.v0, r.v1);
        return r;
    } catch (...) {
        return {};
    }
}

// The atlas's "missing texture" rect, so unknown names are not taken as real.
UvRect missingRect() { return rectOf("tessera_definitely_not_a_texture"); }

// Calls back with each "key=value" of a table text; false stops it.
template <class F>
bool eachPair(std::string_view text, F&& f) {
    while (!text.empty()) {
        auto const end = std::min(text.find(','), text.size());
        auto const one = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (auto const eq = one.find('='); eq != one.npos && !f(one.substr(0, eq), one.substr(eq + 1))) return false;
    }
    return true;
}

// Does a table row's Java state satisfy the match's properties? Ones the row does not mention do.
bool rowAllows(std::string_view props, core::BlockMatch const& m) {
    return eachPair(props, [&](std::string_view key, std::string_view value) {
        return std::ranges::all_of(m.props, [&](auto const& p) { return p.first != key || std::ranges::find(p.second, value) != p.second.end(); });
    });
}

std::vector<std::string> bedrockNamesOf(core::BlockMatch const& m) {
    std::set<std::string> out;
    auto const            snapshot = java::mappings();
    auto const&           table = *snapshot;
    auto                  it    = table.find(m.name);
    if (it == table.end()) return {};
    for (auto const& [props, row] : it->second) {
        // Keep rows whose Java properties satisfy the match's property filters.
        if (!row.name.empty() && rowAllows(props, m)) out.insert(row.name);
    }
    return {out.begin(), out.end()};
}

// A Java texture named after its block ("oak_log", "oak_log_top", "furnace_side"):
// the texture the Bedrock block shows on that face. Covers textures whose Bedrock
// names differ (logs keep their sides under one shared, variant-indexed name).
UvRect blockFaceRect(std::string const& javaTexture) {
    struct Try {
        std::string_view suffix;
        int              face;
    };
    static constexpr Try tries[] = {{"_top", 1}, {"_bottom", 0}, {"_side", 2}, {"_front", 2}, {"", 2}};
    for (auto const& t : tries) {
        if (!std::string_view(javaTexture).ends_with(t.suffix)) continue;
        std::string const block = javaTexture.substr(0, javaTexture.size() - t.suffix.size());
        auto const        snapshot = java::mappings();
        auto const&       table = *snapshot;
        auto              it    = table.find(block);
        if (it == table.end() || it->second.empty()) continue;
        std::string bedrock = it->second.begin()->second.name;
        for (auto const& [props, row] : it->second) // prefer the default-looking row
            if (props.find("axis=y") != std::string::npos) bedrock = row.name;
        try {
            Block const& b = BlockTypeRegistry::get().getDefaultBlockState(HashedString("minecraft:" + bedrock), false);
            auto const*  g = BlockGraphics::getForBlock(b);
            if (!g) continue;
            auto const& set = g->getTexture(uint64(t.face), 0);
            UvRect      r{set._u0, set._v0, set._u1, set._v1};
            if (r.u0 > r.u1) std::swap(r.u0, r.u1);
            if (r.v0 > r.v1) std::swap(r.v0, r.v1);
            if (r.valid()) return r;
        } catch (...) {}
    }
    return {};
}

// ---------------------------------------------------------------------------
// Per-thread caches
// ---------------------------------------------------------------------------
struct BlockNames {
    RenderSnapshot<Snapshot>::Reader reader;
    std::uint64_t revision{};
    std::uint64_t blocksGeneration{};
    unsigned depth{};
    std::unordered_map<Block const*, std::string> names;
    std::map<std::pair<core::BlockMatch const*, Block const*>, bool> states; // stateAllows()
};
thread_local BlockNames tCache;
std::atomic<uint64_t> gBlocksGeneration{1}; // 方块可能整批换代时递增（名字缓存按地址记）

// 按本次实际读到的快照或方块换代；嵌套查询不能清除外层遍历邻居时仍持有的名字引用。
struct NameScope {
    NameScope() {
        auto const blocks = gBlocksGeneration.load(std::memory_order_acquire);
        if (tCache.depth++ == 0 && (tCache.revision != tCache.reader.revision || tCache.blocksGeneration != blocks)) {
            tCache.names.clear(), tCache.states.clear();
            tCache.revision = tCache.reader.revision;
            tCache.blocksGeneration = blocks;
        }
    }
    ~NameScope() { --tCache.depth; }
};

// Called before a block is worked on, never in between: nameOf()'s references must stay good.
void forgetOldBlocks() {
    if (tCache.depth != 0) return; // 嵌套查询由外层 NameScope 负责，别让外层还引用着的名字失效
    if (auto const now = gBlocksGeneration.load(std::memory_order_acquire); tCache.blocksGeneration != now) {
        tCache.names.clear(), tCache.states.clear();
        tCache.blocksGeneration = now;
    }
}

std::string const& nameOf(Block const& block) {
    auto [it, inserted] = tCache.names.try_emplace(&block);
    if (inserted) {
        try {
            auto const& nbt = block.mSerializationId.get();
            if (nbt.contains("name") && nbt.at("name").hold(Tag::String)) it->second = nbt.at("name").get<StringTag>();
            if (it->second.starts_with("minecraft:")) it->second = it->second.substr(10);
        } catch (...) {}
    }
    return it->second;
}

// Can this block be one of the Java states the match names ("oak_stairs:half=top")? As the block
// table pairs them; what Bedrock has no state for does not decide (snowy: javaStatesMatch).
bool stateAllows(core::BlockMatch const& m, Block const& block) {
    auto [it, inserted] = tCache.states.try_emplace({&m, &block}, true);
    if (!inserted) return it->second;
    try {
        std::map<std::string, std::string, std::less<>> have;
        auto const& nbt = block.mSerializationId.get();
        if (nbt.contains("states") && nbt.at("states").hold(Tag::Compound))
            for (auto const& [key, value] : nbt.at("states").get<CompoundTag>()) switch (value.getId()) {
                case Tag::Byte: have[key] = value.get<ByteTag>().data ? "true" : "false"; break;
                case Tag::Int: have[key] = std::to_string(value.get<IntTag>().data); break;
                case Tag::String: have[key] = value.get<StringTag>(); break;
                default: break;
                }
        auto const table = java::mappings();
        auto const rows  = table->find(m.name);
        if (rows == table->end()) return true;
        std::string const& name = nameOf(block);
        it->second = std::ranges::any_of(rows->second, [&](auto const& row) {
            return (!row.first.empty() || rows->second.size() == 1) && row.second.name == name && rowAllows(row.first, m)
                && eachPair(row.second.states, [&](std::string_view key, std::string_view value) {
                       auto const at = have.find(key);
                       return at == have.end() || at->second == value;
                   });
        });
    } catch (...) {}
    return it->second;
}

UvRect faceTexture(Block const& block, int face) {
    try {
        auto const* g = BlockGraphics::getForBlock(block);
        if (!g) return {};
        auto const& set = g->getTexture(uint64(face), 0);
        UvRect      r{set._u0, set._v0, set._u1, set._v1};
        if (r.u0 > r.u1) std::swap(r.u0, r.u1);
        if (r.v0 > r.v1) std::swap(r.v0, r.v1);
        return r;
    } catch (...) {
        return {};
    }
}

// Face direction -> its image axes in the world (u to the right, v upwards on screen),
// matching faceUv's layout, and the outward normal.
struct Axes {
    int right[3], up[3], normal[3];
};
Axes axesOf(core::Dir d) {
    switch (d) {
    case core::Dir::Up: return {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}};
    case core::Dir::Down: return {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}};
    case core::Dir::North: return {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    case core::Dir::South: return {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    case core::Dir::West: return {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}};
    default: return {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
    }
}

core::Dir dirOf(Side s) {
    switch (s) {
    case Side::Top: return core::Dir::Up;
    case Side::Bottom: return core::Dir::Down;
    case Side::North: return core::Dir::North;
    case Side::South: return core::Dir::South;
    case Side::West: return core::Dir::West;
    default: return core::Dir::East;
    }
}

bool sameRect(UvRect const& a, UvRect const& b) {
    constexpr float e = 1e-5f;
    return std::abs(a.u0 - b.u0) < e && std::abs(a.v0 - b.v0) < e && std::abs(a.u1 - b.u1) < e && std::abs(a.v1 - b.v1) < e;
}

// Does the block at p count as "the same" for this face?
bool same(Live const& live, Block const& self, UvRect const& source, Block const& other, core::Dir face) {
    switch (live.rule->connect) {
    case core::Connect::State: return &other == &self;
    case core::Connect::Tile:
        return sameRect(faceTexture(other, int(face)), source) || nameOf(other) == nameOf(self);
    default: return nameOf(other) == nameOf(self);
    }
}

bool isPaneLike(std::string const& name) { return name.ends_with("glass_pane") || name == "iron_bars"; }

// The eight blocks around a face, in its plane. Several rules may ask about the same face, so
// each block, its name and its texture on that side are looked up once.
class Around {
public:
    struct Off {
        int     du, dv;
        uint8_t bit;
    };
    static constexpr Off offs[8] = {
        {-1, 0, core::Left},    {1, 0, core::Right},   {0, 1, core::Up},       {0, -1, core::Down},
        {-1, 1, core::UpLeft},  {1, 1, core::UpRight}, {-1, -1, core::DownLeft}, {1, -1, core::DownRight},
    };
    Around(BlockSource& region, BlockPos const& pos, core::Dir face) : mRegion(region), mPos(pos), mAxes(axesOf(face)), mFace(face) {}
    core::Dir face() const { return mFace; }
    BlockPos  at(size_t i) const {
        auto const& o = offs[i];
        auto const& a = mAxes;
        return {mPos.x + a.right[0] * o.du + a.up[0] * o.dv, mPos.y + a.right[1] * o.du + a.up[1] * o.dv,
                mPos.z + a.right[2] * o.du + a.up[2] * o.dv};
    }
    Block const& block(size_t i) { return look(mBlocks[i], at(i)); }
    Block const& front(size_t i) { // the one before it, as seen
        auto const p = at(i);
        return look(mFronts[i], {p.x + mAxes.normal[0], p.y + mAxes.normal[1], p.z + mAxes.normal[2]});
    }
    std::string const& name(size_t i) {
        if (!mNames[i]) mNames[i] = &nameOf(block(i));
        return *mNames[i];
    }
    UvRect const& texture(size_t i) {
        if (!mTextures[i]) mTextures[i] = faceTexture(block(i), int(mFace));
        return *mTextures[i];
    }

private:
    Block const& look(Block const*& known, BlockPos const& p) {
        if (!known) known = &mRegion.getBlock(p);
        return *known;
    }
    BlockSource&                         mRegion;
    BlockPos const                       mPos;
    Axes const                           mAxes;
    core::Dir const                      mFace;
    std::array<Block const*, 8>          mBlocks{}, mFronts{};
    std::array<std::string const*, 8>    mNames{}; // nameOf()'s, good for as long as the block is worked on
    std::array<std::optional<UvRect>, 8> mTextures{};
};

uint8_t neighbours(Live const& live, Block const& self, UvRect const& source, Around& around) {
    bool const thin = isPaneLike(nameOf(self));
    uint8_t    bits = 0;
    for (size_t i = 0; i < 8; ++i) {
        if (!same(live, self, source, around.block(i), around.face())) continue;
        // The neighbour's face is hidden by a matching block in front of it. Not for
        // thin blocks: at a pane wall's corner the "block in front" is the other wing.
        if (!live.rule->innerSeams && !thin && same(live, self, source, around.front(i), around.face())) continue;
        bits |= Around::offs[i].bit;
    }
    return bits;
}

// ---------------------------------------------------------------------------
// Writing quads
// ---------------------------------------------------------------------------
struct Streams {
    mce::MeshData& md;
    size_t         count;
};

// Attributes of the quad at q interpolated at image position (s, t) in 0..1 of its own
// image rectangle; corner k sits at (sk[k], tk[k]) (each 0 or 1).
struct QuadAttr {
    glm::vec3 pos;
    glm::vec2 uv1;
    uint32_t  color;
    bool      hasUv1, hasColor;
};

uint32_t lerpColor(std::array<uint32_t, 4> const& c, std::array<float, 4> const& w) {
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        float v = 0;
        for (int k = 0; k < 4; ++k) v += w[size_t(k)] * float((c[size_t(k)] >> shift) & 0xFF);
        out |= uint32_t(std::clamp(int(std::lround(v)), 0, 255)) << shift;
    }
    return out;
}

using TilePart = std::pair<core::Range, UvRect>;
void writeQuads(Tessellator& tess, size_t q, V3 const& origin, Side facing, std::span<TilePart const> parts) {
    auto& md        = tess.mMeshData.get();
    auto& positions = md.mPositions.get();
    auto& uv0       = md.mTextureUVs[0].get();
    auto& uv1       = md.mTextureUVs[1].get();
    auto& colors    = md.mColors.get();
    auto& normals   = md.mNormals.get();
    auto& pbr       = md.mPBRTextureIndices.get();

    // The quad's corners in its face image (0..1 of the block face).
    std::array<V2, 4>    img;
    float                iu0 = INFINITY, iv0 = INFINITY, iu1 = -INFINITY, iv1 = -INFINITY;
    for (size_t k = 0; k < 4; ++k) {
        auto const& p = positions[q + k];
        img[k]        = faceUv(facing, {p.x - origin.x, p.y - origin.y, p.z - origin.z});
        iu0 = std::min(iu0, img[k].x), iu1 = std::max(iu1, img[k].x), iv0 = std::min(iv0, img[k].y), iv1 = std::max(iv1, img[k].y);
    }
    if (iu1 - iu0 < 1e-6f || iv1 - iv0 < 1e-6f) return;
    std::array<int, 4> sk, tk;
    for (size_t k = 0; k < 4; ++k) {
        sk[k] = img[k].x > (iu0 + iu1) * 0.5f;
        tk[k] = img[k].y > (iv0 + iv1) * 0.5f;
    }
    std::array<glm::vec3, 4> P;
    std::array<glm::vec2, 4> L;
    std::array<uint32_t, 4>  C{};
    for (size_t k = 0; k < 4; ++k) {
        P[k] = positions[q + k];
        L[k] = uv1.size() > q + k ? uv1[q + k] : glm::vec2{};
        C[k] = colors.size() > q + k ? colors[q + k] : 0xFFFFFFFFu;
    }
    glm::vec4 const normal = normals.size() > q ? normals[q] : glm::vec4{};
    ushort const    pbrIdx = pbr.size() > q ? pbr[q] : ushort(0);

    auto weights = [&](float s, float t) {
        std::array<float, 4> w{};
        for (size_t k = 0; k < 4; ++k) w[k] = (sk[k] ? s : 1 - s) * (tk[k] ? t : 1 - t);
        return w;
    };

    bool first = true;
    for (auto const& [range, rect] : parts) {
        // This part of the face, clipped to the quad.
        float const a0 = std::max(range.u0, iu0), a1 = std::min(range.u1, iu1);
        float const b0 = std::max(range.v0, iv0), b1 = std::min(range.v1, iv1);
        if (a1 - a0 < 1e-6f || b1 - b0 < 1e-6f) continue;
        std::array<glm::vec3, 4> np;
        std::array<glm::vec2, 4> nl;
        std::array<uint32_t, 4>  nc;
        std::array<glm::vec2, 4> nu;
        for (size_t k = 0; k < 4; ++k) {
            float const iu = sk[k] ? a1 : a0, iv = tk[k] ? b1 : b0;
            float const s = (iu - iu0) / (iu1 - iu0), t = (iv - iv0) / (iv1 - iv0);
            auto const  w = weights(s, t);
            glm::vec3   p{0, 0, 0};
            glm::vec2   l{0, 0};
            for (size_t j = 0; j < 4; ++j) p += w[j] * P[j], l += w[j] * L[j];
            np[k] = p;
            nl[k] = l;
            nc[k] = lerpColor(C, w);
            nu[k] = {rect.u0 + iu * (rect.u1 - rect.u0), rect.v0 + iv * (rect.v1 - rect.v0)};
        }
        if (first) { // the original quad becomes the first part
            for (size_t k = 0; k < 4; ++k) {
                positions[q + k] = np[k];
                uv0[q + k]       = nu[k];
                if (uv1.size() > q + k) uv1[q + k] = nl[k];
                if (colors.size() > q + k) colors[q + k] = nc[k];
            }
            first = false;
            continue;
        }
        // Further parts are new quads, emitted through the tessellator so its own
        // bookkeeping (indices, face sorting) stays right.
        auto const& off = tess.mPostTransformOffset.get();
        auto const& sc  = tess.mPostTransformScale.get();
        for (size_t k = 0; k < 4; ++k) {
            tess.mNextUV[0].get() = nu[k];
            if (!uv1.empty()) tess.mNextUV[1].get() = nl[k];
            if (!colors.empty()) tess.mNextColor.get() = nc[k];
            if (!normals.empty()) tess.mNextNormal.get() = normal;
            if (!pbr.empty()) tess.mNextPBRTextureIdx.get() = pbrIdx;
            tess.vertex(np[k].x / sc.x - off.x, np[k].y / sc.y - off.y, np[k].z / sc.z - off.z);
        }
    }
}

// Java states a Bedrock block has no counterpart for, worked out from the world.
// Unknown ones are taken as matching.
bool javaStatesMatch(core::BlockMatch const& m, Block const& block, BlockSource& region, BlockPos const& p) {
    if (!stateAllows(m, block)) return false;
    for (auto const& [key, values] : m.props) {
        std::string actual;
        if (key == "snowy") { // grass, podzol, mycelium: snow (or a snow layer) right above
            auto const& above = nameOf(region.getBlock(BlockPos{p.x, p.y + 1, p.z}));
            actual = (above == "snow_layer" || above == "snow" || above == "minecraft:snow_layer" || above == "minecraft:snow")
                       ? "true"
                       : "false";
        } else continue;
        if (std::find(values.begin(), values.end(), actual) == values.end()) return false;
    }
    return true;
}

bool statesOk(std::set<std::string> const& any, std::map<std::string, std::vector<core::BlockMatch const*>> const& states,
              std::string const& name, Block const& block, BlockSource& region, BlockPos const& p) {
    if (any.contains(name)) return true;
    auto it = states.find(name);
    if (it == states.end()) return true; // matched another way (e.g. by texture)
    for (auto const* m : it->second)
        if (javaStatesMatch(*m, block, region, p)) return true;
    return false;
}

uint8_t overlayNeighbours(Live const& live, Block const& self, BlockSource& region, Around& around) {
    uint8_t bits = 0;
    for (size_t i = 0; i < 8; ++i) {
        if (&around.block(i) == &self) continue;
        std::string const& name = around.name(i);
        bool hit = live.connectBlocks.contains(name) && statesOk(live.connectAny, live.connectStates, name, around.block(i), region, around.at(i));
        if (!hit && !live.connectTiles.empty())
            hit = std::ranges::any_of(live.connectTiles, [&, &t = around.texture(i)](UvRect const& r) { return sameRect(r, t); });
        // Any other block joins only when the rule names no neighbours at all. Names that are
        // not in Bedrock mean no connection (else every seam would get the overlay).
        if (!hit && !live.rule->namesNeighbours) hit = name != nameOf(self) && name != "air";
        if (hit) bits |= Around::offs[i].bit;
    }
    return bits;
}

// Overlays draw with transparent pixels: blocks that get them move to an alpha-tested
// render layer (their own pixels are opaque, so they look the same).
std::mutex                                       gLayerMutex;
struct OriginalLayer {
    BlockRenderLayer layer;
    std::string      name; // the type's name: another type can come to stand at the same address
};
std::unordered_map<BlockType*, OriginalLayer> gOriginalLayers;

// Grass blocks: their texture's alpha is the biome tint mask (opaque layer, nothing is see-
// through), so they cannot move to an alpha-tested layer nor take see-through overlays.
bool tintMasked(Block const& block) {
    auto const& n = nameOf(block);
    return n == "grass_block" || n == "grass"
        || BlockRenderLayer(block.getBlockType().mRenderLayer) == BlockRenderLayer::RenderlayerSeasonsOpaque;
}

void ensureCutout(Block const& block) {
    auto& type = const_cast<BlockType&>(block.getBlockType());
    auto  now  = BlockRenderLayer(type.mRenderLayer);
    if (now != BlockRenderLayer::RenderlayerOpaque || tintMasked(block)) return;
    {
        std::lock_guard lock(gLayerMutex);
        gOriginalLayers.try_emplace(&type, OriginalLayer{now, type.getTypeName()});
    }
    type.mRenderLayer = BlockRenderLayer::RenderlayerAlphatestSingleSide;
    game::requestChunkRebuild();
    if (gLog) gLog->info("CTM: {} now draws in the alpha-tested layer (overlays)", nameOf(block));
}

// Joining a world makes every block type anew and frees the old ones: only types the registry
// still holds are written to (writing to a freed one broke the game's memory: it crashed or
// froze some time after joining again).
void restoreLayers() {
    std::lock_guard lock(gLayerMutex);
    if (gOriginalLayers.empty()) return;
    for (auto const& [name, type] : *BlockTypeRegistry::get().mBlockLookupMap)
        if (auto const it = gOriginalLayers.find(type.get()); type && it != gOriginalLayers.end())
            if (it->second.name == name.getString()) type->mRenderLayer = it->second.layer;
    gOriginalLayers.clear();
}

// Multiplies a mesh colour (ABGR: red in the low byte) by a tint.
uint32_t tinted(uint32_t c, mce::Color const& t) {
    auto ch = [&](int shift, float f) {
        float v = float((c >> shift) & 0xFF) * std::clamp(f, 0.f, 1.f);
        return uint32_t(std::clamp(v + 0.5f, 0.f, 255.f)) << shift;
    };
    return (c & 0xFF000000u) | ch(0, t.r) | ch(8, t.g) | ch(16, t.b);
}

// The biome colour an overlay asks for with tintBlock/tintIndex (OptiFine): grass for now.
std::optional<mce::Color> overlayTint(core::Rule const& r, Block const& block, BlockSource& region, BlockPos const& pos) {
    if (r.tintIndex < 0 || r.tintBlock.empty()) return std::nullopt;
    auto const& b = r.tintBlock;
    if (b != "grass_block" && b != "grass" && b != "short_grass" && b != "tall_grass" && b != "fern" && b != "large_fern")
        return std::nullopt;
    // The policy keeps no state; its colour comes from the biomes around pos.
    alignas(16) std::byte policy[64]{};
    return reinterpret_cast<BiomeColorSampling::GrassTessellationPolicy const*>(policy)->$get(block, region, pos, nullptr);
}

// An overlay: the quad again, a hair in front of the face, showing the tile.
void appendOverlay(Tessellator& tess, size_t q, V3 const& origin, Side facing, core::Dir face, UvRect const& tile,
                   std::optional<mce::Color> const& tint = std::nullopt) {
    auto& md        = tess.mMeshData.get();
    auto& positions = md.mPositions.get();
    auto& uv1       = md.mTextureUVs[1].get();
    auto& colors    = md.mColors.get();
    auto& normals   = md.mNormals.get();
    auto& pbr       = md.mPBRTextureIndices.get();
    auto const& off = tess.mPostTransformOffset.get();
    auto const& sc  = tess.mPostTransformScale.get();
    Axes const  a   = axesOf(face);
    constexpr float lift = 0.001f; // blocks
    std::array<glm::vec3, 4> p;
    std::array<glm::vec2, 4> l;
    std::array<uint32_t, 4>  c;
    std::array<glm::vec2, 4> u;
    for (size_t k = 0; k < 4; ++k) {
        p[k]          = positions[q + k];
        l[k]          = uv1.size() > q + k ? uv1[q + k] : glm::vec2{};
        c[k]          = colors.size() > q + k ? colors[q + k] : 0xFFFFFFFFu;
        if (tint) c[k] = tinted(c[k], *tint);
        V2 const img  = faceUv(facing, {p[k].x - origin.x, p[k].y - origin.y, p[k].z - origin.z});
        u[k]          = {tile.u0 + img.x * (tile.u1 - tile.u0), tile.v0 + img.y * (tile.v1 - tile.v0)};
    }
    glm::vec4 const normal = normals.size() > q ? normals[q] : glm::vec4{};
    ushort const    pbrIdx = pbr.size() > q ? pbr[q] : ushort(0);
    for (size_t k = 0; k < 4; ++k) {
        tess.mNextUV[0].get() = u[k];
        if (!uv1.empty()) tess.mNextUV[1].get() = l[k];
        if (!colors.empty()) tess.mNextColor.get() = c[k];
        if (!normals.empty()) tess.mNextNormal.get() = normal;
        if (!pbr.empty()) tess.mNextPBRTextureIdx.get() = pbrIdx;
        tess.vertex(
            p[k].x / sc.x - off.x + a.normal[0] * lift, p[k].y / sc.y - off.y + a.normal[1] * lift,
            p[k].z / sc.z - off.z + a.normal[2] * lift
        );
    }
}


bool heightOk(core::Rule const& r, int y) {
    if (r.heights.empty()) return true;
    for (auto const& [lo, hi] : r.heights)
        if (y >= lo && y <= hi) return true;
    return false;
}

std::atomic<int> gDiag{0};
std::atomic<int> gPaneDiag{0}; // per-quad lines for panes (set by resolve)

// Pane diagnostics go to their own file, flushed per line: the game log can lose its
// tail when the game crashes on exit.
std::mutex            gDiagFileMutex;
std::filesystem::path gDiagPath;
std::ofstream         gDiagFile;

template <class... Args>
void paneLog(std::format_string<Args...> fmt, Args&&... args) {
    std::lock_guard lock(gDiagFileMutex);
    if (!gDiagFile.is_open()) {
        if (gDiagPath.empty()) return;
        gDiagFile.open(gDiagPath, std::ios::out | std::ios::trunc);
    }
    gDiagFile << std::format(fmt, std::forward<Args>(args)...) << "\n";
    gDiagFile.flush();
}

} // namespace

void setLogger(ll::io::Logger* logger) { gLog = logger; }

void setDiagFile(std::filesystem::path const& path) {
    std::lock_guard lock(gDiagFileMutex);
    gDiagPath = path;
}

std::vector<Sprite> collect() {
    std::set<std::string> files;
    for (auto const& path : folderpacks::current()->list(std::string(kCtmDir)))
        if (path.ends_with(".properties")) files.insert(path);

    auto loaded = std::make_shared<Loaded>();
    std::vector<Sprite> sprites;
    // OptiFine: files in alphabetical order of their file name.
    std::vector<std::string> ordered(files.begin(), files.end());
    std::stable_sort(ordered.begin(), ordered.end(), [](std::string const& a, std::string const& b) {
        return a.substr(a.rfind('/') + 1) < b.substr(b.rfind('/') + 1);
    });
    int                 failed = 0;
    std::vector<size_t> tiles; // into `sprites`: tiles, not their maps
    for (auto const& path : ordered) {
        auto text = readPack(path);
        if (!text) continue;
        std::string error;
        auto        rule = core::parse(path, *text, error);
        if (!rule) {
            ++failed;
            if (gLog) gLog->warn("CTM: {}: {}", path, error);
            continue;
        }
        for (auto const& w : rule->warnings)
            if (gLog) gLog->warn("CTM: {}: {}", path, w);
        for (auto const& tile : rule->tiles) {
            if (tile.kind != core::Tile::Kind::Image || loaded->tileNames.contains(tile.path)) continue;
            auto png = readPack(tile.path);
            if (!png) {
                if (gLog) gLog->warn("CTM: {}: tile {} not found", path, tile.path);
                continue;
            }
            std::string const name = std::format("tessera_ctm_{:016x}", fnv(tile.path));
            loaded->tileNames[tile.path] = name;
            tiles.push_back(sprites.size());
            sprites.push_back({name, std::string(kSpriteDir) + name, std::move(*png)});
            // The tile's labPBR maps (x_n.png, x_s.png), for shader mods: served beside it.
            if (tile.path.ends_with(".png"))
                for (char const* suffix : {"_n", "_s"}) {
                    std::string const mapPath = tile.path.substr(0, tile.path.size() - 4) + suffix + ".png";
                    if (auto map = readPack(mapPath))
                        sprites.push_back({name + suffix, std::string(kSpriteDir) + name + suffix, std::move(*map)});
                }
        }
        loaded->rules.push_back(std::move(*rule));
    }
    ::tessera::core::parallelFor(tiles.size(), javapacks::bakeThreads(), [&](size_t k, unsigned) { // keep cut-out edges clean in the mipmaps
        auto& png = sprites[tiles[k]].png;
        if (auto img = java::decodePng(png)) {
            java::bleedTransparent(*img);
            png = java::encodePng(*img);
        }
    });
    for (size_t const at : tiles) loaded->tilePngs[sprites[at].name] = sprites[at].png;
    studiolink::count("ctm_rules", loaded->rules.size());
    studiolink::count("ctm_tiles", sprites.size());
    if (gLog && (!loaded->rules.empty() || failed))
        gLog->info("CTM: {} rule(s), {} tile image(s) from {} file(s)", loaded->rules.size(), sprites.size(), files.size());
    {
        std::lock_guard lock(gLoadMutex);
        gLoaded = loaded->rules.empty() ? nullptr : loaded;
    }
    return sprites;
}

void resolve() {
    gBlocksGeneration.fetch_add(1, std::memory_order_acq_rel);
    std::shared_ptr<Loaded const> loaded;
    {
        std::lock_guard lock(gLoadMutex);
        loaded = gLoaded;
    }
    if (!loaded) {
        restoreLayers();
        gSnap.publish({});
        gActive.store(false);
        return;
    }
    restoreLayers();
    auto       snap    = std::make_shared<Snapshot>();
    snap->loaded       = loaded;
    UvRect const miss  = missingRect();
    auto valid = [&](UvRect const& r) { return r.valid() && !sameRect(r, miss); };
    for (auto const& rule : loaded->rules) {
        Live live;
        live.rule   = &rule;
        live.biomes = core::biomeFilter(rule.biomes);
        if (!rule.biomes.empty() && live.biomes.any() && gLog)
            gLog->warn("CTM: {}: biomes has no names Tessera knows (numeric ids?); applies everywhere", rule.file);
        for (auto const& tile : rule.tiles) {
            UvRect r{};
            std::string tileName;
            if (tile.kind == core::Tile::Kind::Image)
                if (auto it = loaded->tileNames.find(tile.path); it != loaded->tileNames.end()) {
                    r        = rectOf(it->second);
                    tileName = it->second;
                }
            live.tiles.push_back(valid(r) ? r : UvRect{});
            live.tileNames.push_back(std::move(tileName));
        }
        auto texturesOf = [&](std::string const& name, std::vector<UvRect>& out) {
            bool found = false;
            for (auto const& bedrock : java::bedrockTextureNames(name)) {
                UvRect const r = rectOf(bedrock);
                if (valid(r)) {
                    out.push_back(r);
                    found = true;
                    break;
                }
            }
            if (!found)
                if (UvRect const r = blockFaceRect(name); valid(r)) out.push_back(r);
            // Textures a pack's own models use end up in Tessera's baked images.
            for (auto const& baked : javapacks::bakedTexturesUsing(name)) {
                UvRect const r = rectOf(baked);
                if (valid(r)) out.push_back(r);
            }
        };
        // Names that match nothing are tiles of rules from packs not in the stack (OptiFine
        // skips them): only a rule left with no texture at all is worth a warning.
        std::vector<std::string> unknown;
        std::vector<UvRect> sources;
        for (auto const& name : rule.matchTiles) {
            size_t const before = sources.size();
            texturesOf(name, sources);
            if (sources.size() == before) unknown.push_back(name);
        }
        if (!unknown.empty() && sources.empty() && gLog)
            gLog->warn("CTM: {}: textures {} not found in Bedrock", rule.file, unknown.front());
        for (auto const& name : rule.connectTiles) texturesOf(name, live.connectTiles);
        for (auto const& m : rule.connectBlocks)
            for (auto const& b : bedrockNamesOf(m)) {
                live.connectBlocks.insert(b);
                if (m.props.empty()) live.connectAny.insert(b);
                else live.connectStates[b].push_back(&m);
            }
        live.overlay = rule.method == core::Method::Overlay || rule.method == core::Method::OverlayCtm
                    || rule.method == core::Method::OverlayFixed || rule.method == core::Method::OverlayRandom
                    || rule.method == core::Method::OverlayRepeat;
        for (auto const& m : rule.matchBlocks)
            for (auto const& b : bedrockNamesOf(m)) {
                live.blocks.insert(b);
                if (m.props.empty()) live.matchAny.insert(b);
                else live.matchStates[b].push_back(&m);
            }
        if (sources.empty() && live.blocks.empty()) {
            if (gLog) gLog->warn("CTM: {}: matches nothing in Bedrock", rule.file);
            continue;
        }
        int const index = int(snap->live.size());
        snap->byTile.add(snap->live.size(), sources);
        for (auto const& b : live.blocks) snap->byBlock[b].push_back(index);
        snap->live.push_back(std::move(live));
    }
    if (gLog) {
        gLog->info("CTM: {} rule(s) active ({} by texture, {} block name(s))", snap->live.size(), snap->byTile.size(),
                   snap->byBlock.size());
    }
    bool const enabled = !snap->live.empty();
    gSnap.publish(enabled ? std::move(snap) : nullptr);
    gActive.store(enabled);
    gDiag.store(debugLogging() ? 40 : 0);
    gBiomeDiag.store(debugLogging());
    gPaneDiag.store(0); // per-quad pane lines: raise to debug panes again
}

bool active() { return gActive.load(std::memory_order_relaxed); }

void apply(Tessellator& tess, size_t begin, size_t end, Block const& block, BlockPos const& pos, BlockSource& region) {
    auto const snap = gSnap.read(tCache.reader);
    if (!snap) return;
    auto& md        = tess.mMeshData.get();
    auto& positions = md.mPositions.get();
    auto& uv0       = md.mTextureUVs[0].get();
    end             = std::min({end, positions.size(), uv0.size()});
    if (end <= begin) return;

    forgetOldBlocks();
    NameScope const names;
    std::string const& name   = nameOf(block);
    auto const         byName = snap->byBlock.find(name);
    bool const paneLike = isPaneLike(name);
    // 玻璃板与铁栏即使没有匹配规则也要消除相邻边，不能一起短路。
    if (!paneLike && !snap->byTile.size() && byName == snap->byBlock.end()) return;

    auto const& off    = tess.mPostTransformOffset.get();
    auto const& sc     = tess.mPostTransformScale.get();
    V3 const    origin = {(pos.x + off.x) * sc.x, (pos.y + off.y) * sc.y, (pos.z + off.z) * sc.z};

    // The biome's name, looked up once per block and only when a rule asks.
    std::optional<std::string> biome;
    auto biomeAt = [&]() -> std::string const& {
        if (!biome) {
            biome.emplace();
            try {
                *biome = region.getBiome(pos).mHash->getString();
            } catch (...) {}
            if (gLog && gBiomeDiag.load(std::memory_order_relaxed)) {
                std::lock_guard lock(gBiomeSeenMutex);
                if (gBiomeSeen.insert(*biome).second) gLog->info("CTM: biome '{}' (first seen at {},{},{})", *biome, pos.x, pos.y, pos.z);
            }
        }
        return *biome;
    };

    // The block's own rules, less those for another of its states.
    static thread_local std::vector<Live const*> own;
    own.clear();
    if (byName != snap->byBlock.end())
        for (int i : byName->second)
            if (auto const& l = snap->live[size_t(i)]; statesOk(l.matchAny, l.matchStates, name, block, region, pos)) own.push_back(&l);

    std::vector<std::pair<Live const*, UvRect>> overlays;
    for (size_t q = begin; q + 4 <= end; q += 4) {
        V3 p[4];
        float cu = 0, cv = 0;
        for (size_t k = 0; k < 4; ++k) {
            p[k] = {positions[q + k].x, positions[q + k].y, positions[q + k].z};
            cu += uv0[q + k].x * 0.25f, cv += uv0[q + k].y * 0.25f;
        }
        auto const facing = quadFacing(p, origin);
        if (facing.tilted || facing.side == Side::Center) continue;
        core::Dir const face = dirOf(facing.side);

        // Panes and bars stacked on the same kind: Java hides the edge strips between
        // them (so a seamless wall has a frame only at its top); Bedrock draws them.
        // Collapse those quads to a point.
        bool const paneDiag = paneLike && gPaneDiag.load(std::memory_order_relaxed) > 0;
        if (paneDiag && gPaneDiag.fetch_sub(1) > 0) {
            V3 mn{INFINITY, INFINITY, INFINITY}, mx{-INFINITY, -INFINITY, -INFINITY};
            for (auto const& v : p)
                mn = {std::min(mn.x, v.x), std::min(mn.y, v.y), std::min(mn.z, v.z)},
                mx = {std::max(mx.x, v.x), std::max(mx.y, v.y), std::max(mx.z, v.z)};
            paneLog("pane {} @({},{},{}) q{} face {} local [{:.3f},{:.3f},{:.3f}]-[{:.3f},{:.3f},{:.3f}] uv [{:.5f},{:.5f}]", name,
                       pos.x, pos.y, pos.z, q - begin, int(face), (mn.x - origin.x) / sc.x, (mn.y - origin.y) / sc.y,
                       (mn.z - origin.z) / sc.z, (mx.x - origin.x) / sc.x, (mx.y - origin.y) / sc.y, (mx.z - origin.z) / sc.z, cu, cv);
        }
        if ((face == core::Dir::Up || face == core::Dir::Down) && paneLike) {
            float const ly = (p[0].y - origin.y) / sc.y;
            bool const  up = face == core::Dir::Up;
            if (std::abs(ly - (up ? 1.0f : 0.0f)) < 1e-3f) {
                BlockPos const other{pos.x, pos.y + (up ? 1 : -1), pos.z};
                if (nameOf(region.getBlock(other)) == name) {
                    for (size_t k = 1; k < 4; ++k) positions[q + k] = positions[q];
                    if (paneDiag) paneLog("  -> edge hidden");
                    continue;
                }
            }
        }

        // Candidates: texture rules first (file order), then the block's; highest weight
        // wins. Overlays are collected separately: each one that matches is drawn.
        Live const*              best = nullptr;
        UvRect                   source{};
        Around                   around(region, pos, face);
        overlays.clear();
        auto consider = [&](Live const& l, UvRect const& src) {
            if (!(l.rule->faces & core::dirBit(face)) || !heightOk(*l.rule, pos.y)) return;
            if (!l.biomes.any() && !core::biomeOk(l.biomes, biomeAt())) return;
            if (l.overlay) {
                if (std::none_of(overlays.begin(), overlays.end(), [&](auto const& o) { return o.first == &l; }))
                    overlays.emplace_back(&l, src);
                return;
            }
            if (!best || l.rule->weight > best->rule->weight) best = &l, source = src;
        };
        snap->byTile.visit(cu, cv, [&](size_t i, UvRect const& r) { consider(snap->live[i], r); });
        if (!own.empty()) {
            UvRect const faceSource = faceTexture(block, int(face));
            for (auto const* l : own) consider(*l, faceSource);
        }
        // Overlays first: they copy the quad as it is now (before a split moves it).
        // Not on grass blocks: their alpha is a tint mask, so an overlay's see-through
        // pixels cannot be drawn there.
        if (!overlays.empty() && tintMasked(block)) overlays.clear();
        for (auto const& [ov, ovSource] : overlays) {
            auto const& r = *ov->rule;
            std::vector<int> tiles;
            switch (r.method) {
            case core::Method::Overlay: tiles = core::overlayTiles(overlayNeighbours(*ov, block, region, around)); break;
            case core::Method::OverlayCtm:
                tiles = {core::ctmTile(neighbours(*ov, block, ovSource, around))};
                break;
            case core::Method::OverlayFixed: tiles = {0}; break;
            case core::Method::OverlayRandom: tiles = {core::randomTile(r, pos.x, pos.y, pos.z, face)}; break;
            case core::Method::OverlayRepeat: {
                Axes const a = axesOf(face);
                tiles = {core::repeatTile(r, pos.x * a.right[0] + pos.y * a.right[1] + pos.z * a.right[2],
                                          -(pos.x * a.up[0] + pos.y * a.up[1] + pos.z * a.up[2]))};
                break;
            }
            default: break;
            }
            bool                      drew = false;
            std::optional<mce::Color> tint;
            bool                      tintDone = false;
            for (int t : tiles)
                if (t >= 0 && size_t(t) < ov->tiles.size() && ov->tiles[size_t(t)].valid()) {
                    if (!tintDone) {
                        tintDone = true;
                        try {
                            tint = overlayTint(r, block, region, pos);
                        } catch (...) {}
                    }
                    appendOverlay(tess, q, origin, facing.side, face, ov->tiles[size_t(t)], tint);
                    drew = true;
                }
            if (drew) ensureCutout(block);
        }
        if (!best) continue;
        auto const& rule = *best->rule;

        // 整面仅一片，compact 最多四个象限；不在逐面路径分配临时数组。
        std::array<TilePart, core::kQuarters.size()> parts;
        size_t count = 0;
        auto whole = [&](int tile) {
            if (tile < 0 || size_t(tile) >= best->tiles.size() || !best->tiles[size_t(tile)].valid()) return;
            parts[count++] = {{0, 0, 1, 1}, best->tiles[size_t(tile)]};
        };
        switch (rule.method) {
        case core::Method::Compact: {
            uint8_t const nb       = neighbours(*best, block, source, around);
            auto const    quarters = core::compactQuarters(nb);
            if (paneDiag)
                paneLog("  -> compact neighbours {:08b} quarters {} {} {} {}", nb, quarters[0], quarters[1], quarters[2], quarters[3]);
            bool const uniform  = std::all_of(quarters.begin(), quarters.end(), [&](int t) { return t == quarters[0]; });
            if (uniform) whole(quarters[0]);
            else
                for (size_t i = 0; i < 4; ++i) {
                    int const t = quarters[i];
                    if (size_t(t) < best->tiles.size() && best->tiles[size_t(t)].valid())
                        parts[count++] = {core::kQuarters[i], best->tiles[size_t(t)]};
                }
            break;
        }
        case core::Method::Ctm: whole(core::ctmTile(neighbours(*best, block, source, around))); break;
        case core::Method::Horizontal:
            whole(core::horizontalTile(neighbours(*best, block, source, around)));
            break;
        case core::Method::Vertical: whole(core::verticalTile(neighbours(*best, block, source, around))); break;
        case core::Method::HorizontalVertical:
            whole(core::horizontalVerticalTile(neighbours(*best, block, source, around)));
            break;
        case core::Method::VerticalHorizontal:
            whole(core::verticalHorizontalTile(neighbours(*best, block, source, around)));
            break;
        case core::Method::Fixed: whole(0); break;
        case core::Method::Random: whole(core::randomTile(rule, pos.x, pos.y, pos.z, face)); break;
        case core::Method::Repeat: {
            Axes const a  = axesOf(face);
            int const  cu = pos.x * a.right[0] + pos.y * a.right[1] + pos.z * a.right[2];
            int const  cv = -(pos.x * a.up[0] + pos.y * a.up[1] + pos.z * a.up[2]); // image v grows downwards
            whole(core::repeatTile(rule, cu, cv));
            break;
        }
        case core::Method::Top: {
            if (face == core::Dir::Up || face == core::Dir::Down) break;
            BlockPos const above{pos.x, pos.y + 1, pos.z};
            if (same(*best, block, source, region.getBlock(above), face)) whole(0);
            break;
        }
        default: break;
        }
        if (!count) continue;
        if (count > 1 && tess.mApplyTransform) count = 1; // cannot add quads through a transform
        if (gLog && gDiag.load(std::memory_order_relaxed) > 0 && gDiag.fetch_sub(1) > 0)
            gLog->info("CTM: {} @({},{},{}) face {} rule {} -> {} part(s)", name, pos.x, pos.y, pos.z, int(face), rule.file,
                       count);
        writeQuads(tess, q, origin, facing.side, {parts.data(), count});
    }
}

std::optional<int> originalLayer(Block const& block) {
    std::lock_guard lock(gLayerMutex);
    auto const      it = gOriginalLayers.find(const_cast<BlockType*>(&block.getBlockType()));
    return it == gOriginalLayers.end() ? std::nullopt : std::optional<int>(int(it->second.layer));
}

void ensureGeometryLayer(Block const& block, bool cutout, bool translucent) {
    auto& type = const_cast<BlockType&>(block.getBlockType());
    // Blocks drawn in more than one layer (cauldrons, honey, slime) pick their draw pass their
    // own way: a moved layer makes them vanish.
    if (type.getExtraRenderLayers() != 0) return;
    auto const now   = BlockRenderLayer(type.mRenderLayer);
    bool const blend = now == BlockRenderLayer::RenderlayerBlend || now == BlockRenderLayer::RenderlayerBlendToOpaque;
    bool const opaque = now == BlockRenderLayer::RenderlayerOpaque || now == BlockRenderLayer::RenderlayerSeasonsOpaque;
    // Overlapping model parts in a sorted (blended) layer show through each other; but
    // half see-through textures (stained glass) need that layer, or they turn clear.
    if (blend && translucent) return;
    if (!blend && !(cutout && opaque)) return;
    {
        std::lock_guard lock(gLayerMutex);
        if (!gOriginalLayers.try_emplace(&type, OriginalLayer{now, type.getTypeName()}).second) return;
    }
    type.mRenderLayer = BlockRenderLayer::RenderlayerAlphatestSingleSide;
    game::requestChunkRebuild();
    if (gLog) gLog->info("P5: {} now draws in the alpha-tested layer (was {})", nameOf(block), int(now));
}

std::vector<std::string> textureNames() {
    std::lock_guard lock(gLoadMutex);
    if (!gLoaded) return {};
    std::set<std::string> names;
    for (auto const& [_, name] : gLoaded->tileNames) names.insert(name);
    return {names.begin(), names.end()};
}

std::string texturePng(std::string const& name) {
    std::lock_guard lock(gLoadMutex);
    if (!gLoaded) return {};
    auto const it = gLoaded->tilePngs.find(name);
    return it == gLoaded->tilePngs.end() ? std::string{} : it->second;
}

std::string queryFace(Block const& block, int face, std::uint8_t neighbours, int x, int y, int z, bool aboveSame) {
    static constexpr core::Dir kFace[6] = {core::Dir::West, core::Dir::East, core::Dir::Down,
                                           core::Dir::Up, core::Dir::North, core::Dir::South};
    static constexpr int       kSlot[6] = {4, 5, 0, 1, 2, 3};
    if (face < 0 || face >= 6) return {};
    auto const snap = gSnap.read(tCache.reader);
    if (!snap) return {};
    try {
        forgetOldBlocks();
        NameScope const names;
        auto const& name = nameOf(block);
        UvRect const      source = faceTexture(block, kSlot[face]);
        Live const*       best = nullptr;
        auto const        dir = kFace[face];
        auto consider = [&](Live const& live) {
            if (!(live.rule->faces & core::dirBit(dir)) || !live.biomes.any() || !heightOk(*live.rule, y)) return;
            if (live.overlay) return;
            if (!best || live.rule->weight > best->rule->weight) best = &live;
        };
        bool const sourceValid = source.valid();
        float const cu = (source.u0 + source.u1) * 0.5f;
        float const cv = (source.v0 + source.v1) * 0.5f;
        if (sourceValid) snap->byTile.visit(cu, cv, [&](size_t i, UvRect const&) { consider(snap->live[i]); });
        auto const byName = snap->byBlock.find(name);
        if (byName != snap->byBlock.end())
            for (int i : byName->second) {
                auto const& live = snap->live[size_t(i)];
                // As statesOk, without a world: snow above is taken as not there.
                auto const states = live.matchStates.find(name);
                bool const ok     = live.matchAny.contains(name) || states == live.matchStates.end()
                             || std::ranges::any_of(states->second, [&](core::BlockMatch const* m) {
                                    return stateAllows(*m, block) && std::ranges::all_of(m->props, [](auto const& p) {
                                        return p.first != "snowy" || std::ranges::find(p.second, "false") != p.second.end();
                                    });
                                });
                if (ok) consider(live);
            }
        if (!best) return {};
        auto const& rule = *best->rule;
        int tile = -1;
        switch (rule.method) {
        case core::Method::Ctm: tile = core::ctmTile(neighbours); break;
        case core::Method::Compact: {
            auto const q = core::compactQuarters(neighbours);
            if (std::ranges::all_of(q, [&](int v) { return v == q[0]; })) tile = q[0];
            break;
        }
        case core::Method::Horizontal: tile = core::horizontalTile(neighbours); break;
        case core::Method::Vertical: tile = core::verticalTile(neighbours); break;
        case core::Method::HorizontalVertical: tile = core::horizontalVerticalTile(neighbours); break;
        case core::Method::VerticalHorizontal: tile = core::verticalHorizontalTile(neighbours); break;
        case core::Method::Fixed: tile = 0; break;
        case core::Method::Random: tile = core::randomTile(rule, x, y, z, dir); break;
        case core::Method::Repeat: {
            Axes const a = axesOf(dir);
            int const cuPos = x * a.right[0] + y * a.right[1] + z * a.right[2];
            int const cvPos = -(x * a.up[0] + y * a.up[1] + z * a.up[2]);
            tile = core::repeatTile(rule, cuPos, cvPos);
            break;
        }
        case core::Method::Top:
            if (face != 3 && face != 2 && aboveSame) tile = 0;
            break;
        default: break;
        }
        if (tile < 0 || size_t(tile) >= best->tileNames.size()) return {};
        return best->tileNames[size_t(tile)];
    } catch (...) {
        return {};
    }
}

} // namespace tessera::game::ctm
