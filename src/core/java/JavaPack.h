// Tessera - Java resource pack baking (platform independent, no game headers).
//
// Reads a Java-layout pack (assets/minecraft/blockstates, models, textures), takes
// Java input states and maps them through the external StructGen library, renders each of the
// six faces of the state's models flat ("bakes" them) and produces Tessera rules in
// the state_textures.json format plus the images those rules point at.
// C++ native Java resource-pack baker.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tessera::java {

struct Image;
// A texture's animation (its .png.mcmeta): the image itself holds the first frame shown.
struct Animation {
    std::vector<Image> frames;               // each picture of the strip
    std::vector<std::pair<int, int>> order;  // (picture, ticks), as shown
    bool               interpolate = false;
    int                length = 0;           // ticks
};

struct Image {
    int                   width  = 0;
    int                   height = 0;
    std::vector<uint32_t> pixels; // RGBA, R in the low byte (little-endian bytes R,G,B,A)
    std::shared_ptr<Animation const> anim; // Java block textures only

    bool     empty() const { return width <= 0 || height <= 0; }
    uint32_t at(int x, int y) const { return pixels[size_t(y) * size_t(width) + size_t(x)]; }
    bool     anyOpaque() const;
};

// Decodes a PNG (any colour type) to RGBA. nullopt when it is not a readable image.
std::optional<Image> decodePng(std::string const& bytes);
// Encodes RGBA to PNG bytes.
std::string encodePng(Image const& image);
// Gives fully transparent pixels the colour of their nearest opaque neighbours (alpha stays 0),
// so mipmaps and filtering do not pull a stray colour (often white) into cut-out edges.
void bleedTransparent(Image& image, int passes = 16);
// Half as wide and high, each pixel the mean of four. data: the channels are numbers of their own
// (a shader map); else a colour counts by its alpha, and edges stay cut out.
Image halved(Image const& image, bool data);
// Writes the part of an atlas's smaller level (1: half, 2: a quarter...) that shows the given
// rectangle of the full-size atlas, each pixel the mean of those it covers, as the game does.
void shrinkRegion(uint32_t const* atlas, int width, int height, int x, int y, int w, int h, int level, uint32_t* smaller);

// Where pack files come from. Paths are relative to the pack root, "/"-separated,
// e.g. "assets/minecraft/models/block/lever.json".
class Assets {
public:
    virtual ~Assets() = default;
    virtual std::optional<std::string> read(std::string const& path) const = 0;
    // Every copy of the file, highest priority first (a stack of packs can hold several;
    // Java merges blockstate files across packs).
    virtual std::vector<std::string> readAll(std::string const& path) const {
        if (auto d = read(path)) return {*d};
        return {};
    }
    // Every file whose path starts with prefix.
    virtual std::vector<std::string> list(std::string const& prefix) const = 0;
    // A number, found without reading the file, that changes whenever read(path) would give
    // something else (the file's size and time, a zip entry's CRC): 0 when there is no such
    // file, nothing when it cannot be told that way.
    virtual std::optional<uint64_t> stamp(std::string const& path) const {
        (void)path;
        return std::nullopt;
    }
};

// FNV-1a over bytes, for stamps.
inline uint64_t stampMix(uint64_t h, void const* data, size_t size) {
    auto const* p = static_cast<unsigned char const*>(data);
    for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

// Incremental baking. A bake is made of units: one per Java block, and "@items" (block items
// with a shape of their own). Each unit's output depends only on the inputs it read, so a unit
// whose inputs are unchanged can be taken from an earlier bake as it is.
struct BakeInput {
    char        kind = 0; // 'r' read, 'a' readAll, 'l' list (pack); 'v' any vanilla file (key empty);
                          // 'u' packBedrockTexture, 't' fallbackTexture; 'e' whether the pack's
                          // listing of models/ or textures/ has this file
    std::string key;
};
struct BakeUnit {
    std::vector<BakeInput> inputs;     // each once, in the order first read
    std::string            context;    // "@items": the blocks baked with their own shape
    std::string            rules;      // the unit's rules as JSON array elements, comma separated
    size_t                 rules_n = 0;
    int                    count   = -1; // BakeResult::rulesPerBlock (-1: none)
    bool                   shaped  = false;
    size_t                 itemShapes = 0;
    std::vector<std::string> textures; // names of the images its rules use (pbr maps: name + "_n"/"_s")
    std::map<std::string, std::vector<std::string>> sources; // name -> Java textures drawn into it
    std::vector<std::string> problems;
};

inline constexpr std::string_view kLargeFace = "_hd";
// The same for a grass block's top that the model tints.
inline constexpr std::string_view kGrassTop = "_grasstop";

struct BakeOptions {
    // The pack itself (always read first).
    Assets const* pack = nullptr;
    // Optional vanilla Java assets, read when the pack lacks a file (built-in stand-ins are used
    // for what it does not have).
    Assets const* vanilla = nullptr;
    // Optional: the pack's own Bedrock texture for a Java texture name ("block/stone" ->
    // textures/blocks/stone.png of a Bedrock pack), used before the vanilla Java texture, so a
    // Bedrock pack that adds Java models keeps its own pictures. nullopt when the pack has none.
    std::function<std::optional<Image>(std::string const&)> packBedrockTexture;
    // Optional last resort for textures neither source has (in game: the Bedrock
    // texture of the same name). Gets the Java texture name, e.g. "block/stone".
    std::function<std::optional<Image>(std::string const&)> fallbackTexture;
    // Prefix of the generated texture names (they become "<prefix><hash>").
    std::string texturePrefix = "jt_";
    // Incremental baking: record what each unit reads and makes (BakeResult::units), and ask
    // reuse for an earlier bake of a unit first. reuse gets the unit's name and context (see
    // BakeUnit) and returns that earlier output when the caller has one whose inputs are all as
    // they are now; its images are the caller's to supply (they are not in BakeResult::textures).
    bool trackUnits = false;
    // Face images are drawn at most this many times 16 pixels wide. Those of more than 4 times (64
    // pixels) have names ending in kLargeFace: the first to be halved when the atlas has no room.
    int maxScale = 4;
    // Called as the bake goes: units done of all (reused ones count too). May be called on the
    // baking thread; keep it cheap. What it throws ends the bake (bake() throws it on).
    std::function<void(size_t done, size_t total)> progress;
    // Threads to bake blocks on (0: as many as the machine has, up to 6; 1: this one only).
    // Each thread keeps its own memos, so more threads need more memory.
    unsigned threads = 0;
    std::function<std::optional<BakeUnit>(std::string const& unit, std::string const& context)> reuse;
};

struct BakeResult {
    std::string                  rulesJson;                // {"format_version":1,"rules":[...]}
    std::map<std::string, Image> textures;                 // name -> image
    // name -> the Java textures drawn into it ("block/glass"), for connected-texture
    // rules that name a texture a pack's model uses.
    std::map<std::string, std::vector<std::string>> textureSources;
    std::map<std::string, int>   rulesPerBlock;            // Java block -> rules made
    std::vector<std::string>     problems;                 // things that could not be baked
    size_t                       ruleCount = 0;
    size_t                       itemShapes = 0;           // rules that shape a block drawn as an item
    // Shader maps of baked images, from the packs' labPBR textures (x_n.png, x_s.png), laid out
    // like the image and kept in labPBR form: "<name>_n" and "<name>_s". Only for images some
    // source texture has maps for.
    std::map<std::string, Image> pbrTextures;
    // (Also in it: "<name>_a<ticks><b|f>", the frames of an image drawn from animated textures, one
    // under the other, each shown that many ticks, blended into the next (b) or not (f).)
    // With trackUnits: the units baked now (images in textures / pbrTextures), and the names of
    // those taken from reuse.
    std::map<std::string, BakeUnit> units;
    std::vector<std::string>        reused;
};

BakeResult bake(BakeOptions const& options);
// Java's "uvlock": where a UV (0..16) of a face (0 down 1 up 2 north 3 south 4 west 5 east) goes when
// its model is turned by the blockstate's x, then y (degrees), so the picture keeps its place in the
// world. Java moves every corner's UV this way, explicit ones and those of turned elements included.
std::pair<double, double> lockedUv(int face, int rx, int ry, int rz, double u, double v);
// Why the baker leaves a Java block (no namespace) to the game on purpose, or nullopt.
std::optional<std::string> blockSkipReason(std::string const& javaBlock);

// An item's inventory icon from a Java item model ("item/diamond_sword", or a pack path
// ending in .json): the "layer0", "layer1"... textures stacked (item/generated), or for a
// model with elements its south face, flattened. nullopt when nothing could be drawn.
// flatOnly: a model with elements (a 3D block or item model) gives nullopt instead of its front.
std::optional<Image> renderItemIcon(BakeOptions const& options, std::string const& model, bool flatOnly = false);

// One quad of a held item's mesh, cut per texel as Bedrock builds held items from their icon,
// in the icon's pixels (x right, y through it, z down the picture; a flat item is 0..16 x 0..1 x
// 0..16). Corners go round with cross(p1 - p0, p3 - p0) facing out; color is one texel (RGBA,
// R in the low byte) times its tint.
struct HandQuad {
    std::array<float, 12> pos{};
    std::array<float, 3>  normal{};
    uint32_t              color = 0;
};
// Where Java holds an item in first person: from the item's mesh, on the pixels of a 16 pixel icon
// (x right, y through, z down), to the hand's own space (block units), as 4x4 matrices (column major).
struct HeldPose {
    std::array<float, 16> right{};
    std::array<float, 16> left{};
};
// A model with elements as a held item: the model placed as Java places it relative to a flat
// item when held (third person), dropped or framed; and from there to where the ground and an item
// frame put it, as 4x4 matrices (column major) on the icon's pixels.
struct HandMesh {
    std::vector<HandQuad> quads;
    // The same quads in the model's own space: block units (pixels / 16) on Java's axes
    // (x east, y up, z south), element rotations applied, no display transform.
    std::vector<HandQuad> model;
    HeldPose              held;
    std::array<float, 16> ground{};
    std::array<float, 16> framed{};
    // For items the game holds as tools (hand-equipped: swords, the mace): third person, from the
    // flat item's place to the tool's.
    std::array<float, 16> toolThird{};
};

// Item icons drawn from one pack stack (keeps what it loaded between calls).
class ItemIcons {
public:
    explicit ItemIcons(BakeOptions const& options); // options must outlive this
    ~ItemIcons();
    struct Info {
        bool found    = false; // the model exists (pack, vanilla or built in)
        bool flat     = false; // item/generated layers (no elements)
        bool ownModel = false; // the pack itself holds this model file
        bool touched  = false; // ... or one of the textures it draws
    };
    Info info(std::string const& model);
    // tints: RGB per layer / tintindex. A model with elements is drawn in Java's inventory
    // view (its display.gui transform), unless flatOnly.
    std::optional<Image> icon(std::string const& model, std::vector<uint32_t> const& tints, bool flatOnly);
    // A model with elements as Bedrock's held-item mesh (see HandQuad); nullopt for flat models.
    std::optional<HandMesh> handMesh(std::string const& model, std::vector<uint32_t> const& tints);
    // Where Java holds a flat item model (none for one with elements: its mesh has it).
    std::optional<HeldPose> heldPose(std::string const& model);
    // A flat item model's labPBR maps (normal "_n", specular "_s"), laid out like its icon;
    // nullopt when none of its layers has any.
    std::optional<std::pair<Image, Image>> flatPbr(std::string const& model);

private:
    struct Impl;
    std::unique_ptr<Impl> mImpl;
};
// A texture by pack path ("assets/minecraft/textures/item/x.png") or Java name ("item/x").
std::optional<Image> loadTexture(BakeOptions const& options, std::string const& pathOrName);

// labPBR maps (Java shader packs) in Bedrock's texture-set form, pixel by pixel: the normal map
// (green the DirectX way round) and metalness / emissive / roughness / subsurface.
uint32_t labToBedrockNormal(uint32_t labNormal);
uint32_t labToBedrockMers(uint32_t labSpecular);

// Java's water or lava strip as the game's flipbooks want it: every picture shown equally long, one
// below the other. An empty image when it is no strip of square pictures.
struct FluidStrip {
    Image image;
    int   ticks = 0;     // each picture's; 0: its .mcmeta names no times
    bool  blend = false; // each fades into the next (Java's "interpolate")
};
FluidStrip fluidStrip(Image const& strip, std::string const& meta);

// Identifies this build of the baker (cached bakes from another build are not reused).
std::string bakerVersion();

// Stand-ins for vanilla Java models packs inherit from without shipping them
// ("block/cube_all", "block/oak_button", ...). Used when neither source has the model.
std::optional<std::string> builtinModel(std::string const& name);
// A vanilla blockstate file or item definition (assets/minecraft/blockstates/*.json, items/*.json),
// or the ones there are: from the player's jar (may be null), else as Tessera knows them.
std::optional<std::string> readVanilla(Assets const* jar, std::string const& path);
std::vector<std::string>   listVanilla(Assets const* jar, std::string const& prefix);
// Bedrock texture names (under textures/blocks/) to try for a Java texture.
std::vector<std::string> bedrockTextureNames(std::string const& javaTexture);
// The Bedrock picture for a Java texture, laid out as Java's (a few lie turned in Bedrock, a chain is
// two pictures there). load: a Bedrock texture by name, as bedrockTextureNames gives it.
std::optional<Image> bedrockAsJava(std::string const& javaTexture, std::function<std::optional<Image>(std::string const& bedrockName)> const& load);

// Java block name (no namespace) -> its Java states -> Bedrock name and states.
struct BedrockState {
    int         dataVersion = 0;
    std::string name;   // Bedrock block name; "minecraft:" stripped
    std::string states; // "key=value,key=value" as in the table
};
using MappingTable = std::map<std::string, std::map<std::string, BedrockState>>;
std::shared_ptr<MappingTable const> mappings(); // 持有快照，切档时旧任务仍能读完

} // namespace tessera::java
