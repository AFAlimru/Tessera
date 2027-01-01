#include "game/StudioLink.h"
#include "game/Items.h"
#include "game/CitIndex.h"
#include "game/Engine.h"
#include "game/FolderPacks.h"
#include "game/ItemFacts.h"
#include "game/JavaPacks.h"
#include "game/RenderSnapshot.h"

#include "core/Parallel.h"
#include "core/item/Cit.h"
#include "core/item/ItemDef.h"
#include "core/item/ItemIds.h"
#include "core/java/JavaPack.h"

#include "ll/api/io/Logger.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/memory/Signature.h"
#include "mc/client/renderer/Tessellator.h"
#include "mc/client/renderer/TessellatorQuadInfo.h"
#include "mc/deps/renderer/MatrixStack.h"
#include "mc/deps/core/math/Matrix.h"
#include "mc/world/level/block/BlockType.h"
#include "mc/client/gui/screens/ScreenContext.h"
#include "mc/client/renderer/texture/TextureTessellator.h"
#include "mc/deps/minecraft_renderer/renderer/MeshData.h"

#include "mc/deps/core/math/Color.h"
#include "mc/world/item/ItemDescriptor.h"
#include "mc/client/renderer/game/ItemInHandRenderer.h"
#include "mc/client/renderer/blockActor/BlockActorRenderDispatcher.h"
#include "mc/client/renderer/blockActor/BlockActorRenderer.h"
#include "mc/deps/minecraft_renderer/renderer/MeshContext.h"
#include "mc/deps/renderer/Camera.h"
#include "mc/world/level/block/BlockShape.h"
#include "mc/client/renderer/block/BlockGraphics.h"
#include "mc/world/level/block/Block.h"
#include "mc/client/gui/controls/renderers/InventoryItemRenderer.h"
#include "mc/deps/core/utility/PropertyBag.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/json/Value.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/gui/screens/controllers/ContainerScreenController.h"
#include "mc/client/renderer/actor/ItemRenderChunkType.h"
#include "mc/client/renderer/BaseActorRenderContext.h"
#include "mc/client/renderer/actor/ItemRenderer.h"
#include "mc/client/renderer/texture/TextureUVCoordinateSet.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/core/file/Path.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/PlayerUIContainer.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/world/item/BlockItem.h"
#include "mc/world/item/HumanoidArmorItem.h"
#include "mc/world/item/Item.h"

#include "mc/world/item/ItemStack.h"
#include "mc/world/item/ItemStackBase.h"
#include "mc/world/item/ResolvedItemIconInfo.h"
#include "mc/world/item/enchanting/Enchant.h"
#include "mc/world/item/enchanting/EnchantUtils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <atomic>
#include <utility>
#include <cstring>
#include <array>
#include <chrono>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>


namespace tessera::game::items {
namespace {

ll::io::Logger* gLog = nullptr;

constexpr std::string_view kSpriteDir = "textures/tessera_java/";
// Tessera's white sprites in the item atlas, one per icon size n (tessera_cit_alpha_<n>): n x n
// texels, texel (a % 16, a / 16) has alpha a, the rest are clear. While a held 3D model's mesh is
// built the game is handed the one of its icon's size as the item's icon, so the boxes it builds
// tell where each alpha's texel is, and the game sizes the mesh as it sizes the icon everywhere
// else (item frames go by the icon).
constexpr std::string_view kAlphaSprite = "tessera_cit_alpha";
thread_local bool           tRampIcon = false;
thread_local std::string    tRampName; // the white sprite for the mesh being built
std::atomic<bool>           gRampSprite{false}; // the sprite is in the atlas


struct Snapshot {
    CitIndex              rules;
    // CIT rules with pictures of the item in use: rule's sprite -> Java's name of the form -> sprite.
    std::map<std::string, std::map<std::string, std::string>> forms;
    std::set<std::string> items; // Java ids, as in the packs
    // Java 1.21.4+ item model definitions (items/<id>.json) and the sprite of each model set.
    std::unordered_map<std::string, itemdef::Definition> defs;
    std::map<itemdef::ModelSet, std::string>             defSprites;
    // Sprites drawn from models with elements (a picture of a 3D model).
    std::set<std::string>                                solidSprites;
    // Sprites with see-through pixels (stained glass panes): in a slot the game draws a
    // stand-in sprite solid, so blocks keep their own see-through icon.
    std::set<std::string>                                seeThroughSprites;
    // Those models as held-item meshes, by sprite.
    std::map<std::string, std::shared_ptr<java::HandMesh const>> handMeshes;
    // Where Java holds the flat ones in first person, by sprite.
    std::map<std::string, std::shared_ptr<java::HeldPose const>> heldPoses;
    // The models' icons' size (the larger side, in pixels).
    std::map<std::string, uint32_t> handIconSize;
    // The size of every icon that is not 16 pixels.
    std::unordered_map<std::string, uint32_t> iconSize;
    // Items (Bedrock names, no namespace) Java draws flat in the hand: every model of their
    // definition is a flat item model.
    std::set<std::string> flatInJava;
};
RenderSnapshot<Snapshot> gSnap;

std::shared_ptr<Snapshot const> snapshot() {
    thread_local RenderSnapshot<Snapshot>::Reader reader;
    return gSnap.read(reader);
}

uint64_t fnv(std::string_view s, uint64_t h = 1469598103934665603ull) {
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

// The Java item a stack is ("tipped_arrow" for Bedrock's arrow with a potion), as packs name it;
// empty when Java has none.
std::string javaId(ItemStackBase const& stack) {
    return itemids::toJava(stack.getTypeName(), stack.getAuxValue()).value_or(std::string{});
}

// Diagnostics, with data/debug.txt: which icon calls arrive, flushed per line (data/cit_diag.log).
std::mutex            gDiagMutex;
std::filesystem::path gDiagPath;
std::ofstream         gDiagFile;
std::atomic<int>      gDiagBudget{0};

std::set<std::string> gDiagSeen;

void diag(std::string const& line) {
    std::lock_guard lock(gDiagMutex);
    if (gDiagBudget.load(std::memory_order_relaxed) <= 0) return;
    if (!gDiagSeen.insert(line).second) return; // each distinct line once
    gDiagBudget.fetch_sub(1, std::memory_order_relaxed);
    if (!gDiagFile.is_open()) {
        if (gDiagPath.empty()) return;
        gDiagFile.open(gDiagPath, std::ios::out | std::ios::trunc);
    }
    gDiagFile << line << std::endl;
    gDiagFile.flush();
}

// Items the game draws from an atlas of their own, a picture per direction or hour.
bool isDial(std::string_view bedrock) {
    return bedrock == "minecraft:clock" || bedrock == "minecraft:compass" || bedrock == "minecraft:recovery_compass";
}

// A compass's needle or a clock's hour, 0..1 as Java has them. frame: the game's picture of it, in the
// order of its atlas (Java's compass_00..31, clock_00..63), or -1: what the player's own shows.
std::optional<float> liveValue(std::string_view bedrock, int frame) {
    if (!isDial(bedrock)) return std::nullopt;
    bool const clock = bedrock == "minecraft:clock", recovery = bedrock == "minecraft:recovery_compass";
    int const n = clock ? 64 : 32;
    if (frame < 0) {
        auto  client = ll::service::getClientInstance();
        auto* player = client ? client->getLocalPlayer() : nullptr;
        if (!player) return std::nullopt;
        frame = clock ? player->mClockSpriteCalc->mFrame : recovery ? player->mRecoveryCompassSpriteCalc->mFrame : player->mCompassSpriteCalc->mFrame;
    }
    if (frame < 0 || frame >= n) return std::nullopt;
    return float(clock ? frame : (frame + 16) % 32) / float(n); // compass_16 is the needle straight up
}

// Java's name of the form a bow, crossbow or fishing rod in use has, by the game's picture of it
// (0: at rest); empty for other items.
std::string formOf(std::string_view id, int frame, ItemStackBase const& stack) {
    if (frame <= 0) return {};
    if (id == "fishing_rod") return "fishing_rod_cast";
    if (id != "bow" && id != "crossbow") return {};
    if (frame <= 3) return std::format("{}_pulling_{}", id, frame - 1);
    if (id == "bow") return {};
    auto const shot = itemfacts::component(stack, "charged_projectiles.0.id");
    return shot && !shot->empty() && shot->front() == "firework_rocket" ? "crossbow_firework" : "crossbow_arrow";
}

// The CIT sprite (item atlas texture name) for a stack, or empty when no rule matches.
// nativeBlock: the game draws this item as a block; pictures of 3D models are then left out
// (the block's own shape, with its item-form rules, is the real thing).
std::string matchSprite(ItemStackBase const& stack, std::shared_ptr<Snapshot const> const& snap,
                        std::string* facts = nullptr, bool gui = true, bool nativeBlock = false, int frame = -1, int useFrame = 0) {
    if (!snap || !stack.mItem) return {};
    std::string const id = javaId(stack);
    if (!snap->items.contains(id)) return {};
    cit::Facts f;
    f.id        = id;
    f.damage    = stack.getDamageValue();
    f.maxDamage = stack.mItem->getMaxDamage();
    f.count     = stack.mCount;
    if (auto name = stack.getCustomName(); !name.empty()) f.name = std::move(name);
    if (facts)
        *facts = std::format("{} name {} damage {}/{} count {}", id, f.name ? "\"" + *f.name + "\"" : std::string("-"), f.damage,
                             f.maxDamage, f.count);
    f.enchantLevel = [&](std::string const& java) {
        int const i = itemfacts::enchantIndex(java);
        return i < 0 ? 0 : EnchantUtils::getEnchantLevel(Enchant::Type(i), stack);
    };
    int const aux = stack.getAuxValue();
    if (id == "potion" || id == "splash_potion" || id == "lingering_potion") f.potion = [aux] { return itemfacts::javaPotion(aux); };
    else if (id == "tipped_arrow") f.potion = [aux] { return itemfacts::javaTippedArrowPotion(aux); };
    else if (id == "suspicious_stew") f.stewEffect = itemfacts::javaStewEffect(aux);
    f.component = [&](std::string const& path) { return itemfacts::component(stack, path); };
    std::string const form = formOf(id, useFrame, stack);
    if (auto const* sprite = snap->rules.match(f)) {
        if (auto const own = snap->forms.find(*sprite); !form.empty() && own != snap->forms.end())
            if (auto const one = own->second.find(form); one != own->second.end()) return one->second;
        return *sprite;
    }
    // No CIT rule: the item's 1.21.4 definition, if the pack has one.
    if (auto d = snap->defs.find(id); d != snap->defs.end()) {
        itemdef::Context ctx;
        ctx.facts          = &f;
        ctx.displayContext = gui ? "gui" : "firstperson_righthand";
        ctx.maxStack       = std::max(1, int(stack.getMaxStackSize()));
        ctx.anyEnchantment = stack.isEnchanted();
        ctx.live           = liveValue(stack.getTypeName(), frame);
        ctx.cast           = form == "fishing_rod_cast";
        if (useFrame <= 3 && form.find("_pulling_") != std::string::npos) ctx.drawn = useFrame == 1 ? 0.25f : useFrame == 2 ? 0.75f : 1.f;
        if (auto set = itemdef::pick(d->second, ctx))
            if (auto sp = snap->defSprites.find(*set); sp != snap->defSprites.end())
                if (!(nativeBlock && snap->solidSprites.contains(sp->second))) return sp->second;
    }
    return {};
}

std::string standInSprite(ItemStackBase const& s);
// Items whose own icon is not a plain sprite (compass, clock: frames of their own atlas).
std::mutex       gAtlasIconMutex;
std::set<short>  gAtlasIconItems;
bool atlasIconItem(short id) {
    std::lock_guard lock(gAtlasIconMutex);
    return gAtlasIconItems.contains(id);
}
// Some classes (armour) hand back their icon already looked up: its place in the atlas and its
// size. With another sprite named, those are dropped so it is looked up by name (left as they
// were, a renderer reading them draws the new sprite at the old one's size).
void clearResolved(ResolvedItemIconInfo& icon) {
    icon.mU0 = icon.mV0 = icon.mU1 = icon.mV1 = 0.f;
    icon.mTexSizeW = icon.mTexSizeH = 0;
}

// Inside ItemRenderer::renderGuiItemNew (the stack on the mouse cursor, item pop-ups): it
// draws a block item shown flat (rails, flowers) from the block atlas whatever atlas the icon
// names, so a Tessera icon (in the item atlas) would come out as a patch of block textures.
// There the block keeps its own icon.
thread_local int tGuiItemNew = 0;

void apply(Item const&, ItemStackBase const& stack, ResolvedItemIconInfo& icon, char const* via, int frame, bool pane) {
    if (tRampIcon) { // a held 3D model's mesh is being built: see kAlphaSprite
        icon.mIconName  = tRampName;
        icon.mIconFrame = 0;
        icon.mIconType  = ItemIconInfoType::Icon;
        return;
    }
    if (auto forced = standInSprite(stack); !forced.empty()) {
        icon.mIconName  = forced;
        icon.mIconFrame = 0;
        icon.mIconType  = ItemIconInfoType::Icon;
        clearResolved(icon);
        return;
    }
    if (tGuiItemNew && stack.mBlock) return;
    if (icon.mIconType != ItemIconInfoType::Icon && stack.mItem) {
        std::lock_guard lock(gAtlasIconMutex);
        gAtlasIconItems.insert(stack.getId());
    }
    std::string facts;
    bool const trace = gDiagBudget.load(std::memory_order_relaxed) > 0;
    auto const snap   = snapshot();
    auto const sprite = matchSprite(stack, snap, trace ? &facts : nullptr, pane, false, pane ? -1 : frame, frame);
    if (trace && facts.empty()) return;
    // In a slot a block item's icon is drawn from the block atlas (see blockItemSprite): one left
    // without a stand-in keeps its own.
    if (pane && stack.mBlock && !sprite.empty() && snap && snap->seeThroughSprites.contains(sprite)) return;
    if (trace)
        diag(std::format("{} via {} frame {} pane {} icon {} -> {}", facts, via, frame, pane, std::string(icon.mIconName),
                         sprite.empty() ? "-" : sprite));
    if (sprite.empty()) return;
    icon.mIconName  = sprite;
    icon.mIconFrame = 0;
    icon.mIconType  = ItemIconInfoType::Icon;
    clearResolved(icon);
}

// A slot renderer keeps a bare copy of its item (id and aux only: no name, no enchantments),
// so CIT rules cannot see what is really in the slot. For the player's own slots the real
// stack is copied in, by the slot's collection name and index.
ItemStack const* playerSlot(std::string const& collection, int index) {
    auto client = ll::service::getClientInstance();
    auto* player = client ? client->getLocalPlayer() : nullptr;
    if (!player || (index < 0 && !collection.empty())) return nullptr;
    if (collection == "hotbar_items" && index < 9) return &player->getInventory().getItem(index);
    if (collection == "inventory_items" && index < 27) return &player->getInventory().getItem(index + 9);
    if (collection == "offhand_items" && index == 0) return &player->getOffhandSlot();
    if (collection.empty()) return &player->mPlayerUIContainer.get().getItem(0); // the stack on the cursor
    return nullptr;
}

// Other screens' slots (chests, furnaces...): the stacks their controller hands out, by
// collection name and index, kept only for items some CIT rule names.
std::mutex                                 gSlotMutex;
std::unordered_map<std::string, ItemStack> gSlotStacks;

std::string slotKey(std::string const& collection, int index) { return collection + "#" + std::to_string(index); }

void recordSlot(std::string const& collection, int index, ItemStackBase const& stack) {
    auto const snap = snapshot();
    if (!snap) return;
    bool wanted = false;
    if (!stack.isNull() && stack.mItem) wanted = snap->items.contains(javaId(stack));
    std::lock_guard lock(gSlotMutex);
    auto const      key = slotKey(collection, index);
    if (wanted) static_cast<ItemStackBase&>(gSlotStacks[key]) = stack;
    else gSlotStacks.erase(key);
}

LL_TYPE_INSTANCE_HOOK(
    ContainerStackHook, ll::memory::HookPriority::Normal, ContainerScreenController,
    &ContainerScreenController::_getVisualItemStack, ItemStackBase const&, std::string const& collectionName,
    int collectionIndex
) {
    auto const& stack = origin(collectionName, collectionIndex);
    try {
        recordSlot(collectionName, collectionIndex, stack);
    } catch (...) {}
    return stack;
}

// The real stack behind a slot (player slots directly, other screens as recorded).
ItemStack const* slotStack(PropertyBag const& bagIn, std::optional<ItemStack>& holder) {
    auto const& bag   = bagIn.mJsonValue.get();
    auto const  name  = bag["#collection_name"].asString("");
    int const   index = bag["#collection_index"].asInt(-1);
    int const idAux = bag["#item_id_aux"].asInt(-1);
    auto      same  = [&](ItemStack const* p) { return p && !p->isNull() && (idAux >> 16) == int(p->getId()); };
    if (ItemStack const* p = playerSlot(name, index)) return same(p) ? p : nullptr;
    std::lock_guard lock(gSlotMutex);
    auto            it = gSlotStacks.find(slotKey(name, index));
    if (it == gSlotStacks.end()) return nullptr;
    holder = it->second;
    return same(&*holder) ? &*holder : nullptr;
}

// Block items draw their slot icon as a block model and never ask getIconInfo, so a matched
// one is shown as a stand-in flat item (a diamond sword: its icon call is hooked) whose icon
// call answers with the CIT sprite. Entries expire when their slot stops updating.
struct StandIn {
    std::string                           sprite;
    std::chrono::steady_clock::time_point seen;
};
std::mutex                                         gStandInMutex;
std::unordered_map<ItemStackBase const*, StandIn> gStandIns;

int standInIdAux() {
    static int const v = [] {
        ItemStack s;
        s.reinit("minecraft:diamond_sword", 1, 0);
        return s.isNull() ? 0 : int(s.getId()) << 16;
    }();
    return v;
}
bool isStandIn(ItemStackBase const& s) {
    std::lock_guard lock(gStandInMutex);
    return gStandIns.contains(&s);
}
void markStandIn(ItemStackBase const& s, std::string const& sprite) {
    std::lock_guard lock(gStandInMutex);
    gStandIns[&s] = {sprite, std::chrono::steady_clock::now()};
}
void forgetStandIn(ItemStackBase const& s) {
    std::lock_guard lock(gStandInMutex);
    gStandIns.erase(&s);
}
std::string standInSprite(ItemStackBase const& s) {
    std::lock_guard lock(gStandInMutex);
    if (gStandIns.empty()) return {};
    auto it = gStandIns.find(&s);
    if (it == gStandIns.end()) return {};
    if (std::chrono::steady_clock::now() - it->second.seen > std::chrono::seconds(2)) {
        gStandIns.erase(it);
        return {};
    }
    return it->second.sprite;
}

// enchants: the real stack's data when it glints, for the stand-in to glint too.
std::string blockItemSprite(InventoryItemRenderer::UpdateData const& data, std::shared_ptr<Snapshot const> const& snap,
                            std::unique_ptr<CompoundTag>& enchants) {
    if (!data.mOwnerPropertyBag || !snap) return {};
    std::optional<ItemStack> holder;
    ItemStack const*         real = slotStack(*data.mOwnerPropertyBag, holder);
    if (!real || real->isNull()) return {};
    // Render type 0: a real block mesh. 1: a block shown as a flat icon. 2: an item icon.
    bool const drawnAsBlock = real->mBlock && int(InventoryItemRenderer::getRenderTypeFromItem(*real)) == 0;
    auto       sprite       = matchSprite(*real, snap, nullptr, true, drawnAsBlock);
    if (sprite.empty()) return {};
    // Item icons are cut out, not blended: a stained pane would be solid. The game's own icon stays.
    if (real->mBlock && snap->seeThroughSprites.contains(sprite)) return {};
    // Plain flat items draw the sprite themselves; blocks and items with their own icon atlas
    // (compass, clock...) need the stand-in.
    if (real->mBlock || atlasIconItem(real->getId()) || int(InventoryItemRenderer::getRenderTypeFromItem(*real)) != 2) {
        if (real->isEnchanted() && real->mUserData) enchants = real->mUserData->clone();
        return sprite;
    }
    return {};
}

thread_local int tSlotUpdate = 0; // inside InventoryItemRenderer::_update

// A block the game shows as a flat icon (lantern, amethyst cluster...) is drawn as a real
// block mesh instead when a pack gives it a 3D item model: the mesh is that model.
LL_STATIC_HOOK(
    RenderTypeHook, ll::memory::HookPriority::Normal, &InventoryItemRenderer::getRenderTypeFromItem, ItemRenderChunkType,
    ItemStack const& item
) {
    auto const type = origin(item);
    try {
        // As the heavy core does: drawn as a block mesh in the hand and in slots alike, which
        // then takes the pack's item shape.
        if (int(type) == 1 && item.mBlock && blockHasItemShape(item.mBlock->getTypeName()))
            return ItemRenderChunkType(0);
    } catch (...) {}
    return type;
}

// In a slot, a block whose shape the slot cannot draw (a lantern's, a torch's) is skipped
// even as a block mesh. While such an item is drawn, the game is handed a copy of its block
// graphics shaped as a plain block (the shared one is untouched: chunks build meanwhile), so
// it goes through renderGuiBlock like the heavy core does, where the item shape replaces it.
thread_local Block const* tSlotBlock = nullptr;
alignas(BlockGraphics) thread_local unsigned char tGraphicsCopy[sizeof(BlockGraphics)];

LL_TYPE_INSTANCE_HOOK(
    SlotItemHook, ll::memory::HookPriority::Normal, ItemRenderer, &ItemRenderer::renderGuiItemInChunk, void,
    BaseActorRenderContext& renderContext, ItemRenderChunkType type, ItemStack const& item, float x, float y,
    float lightMultiplier, float alphaMultiplier, float scale, int frame, bool allowAnimation, int zOrder,
    std::optional<TextureUVCoordinateSet> const& customIconUVCoords
) {
    Block const* const outer = tSlotBlock;
    try {
        tSlotBlock = int(type) == 0 && item.mBlock && blockHasItemShape(item.mBlock->getTypeName()) ? static_cast<Block const*>(item.mBlock) : nullptr;
    } catch (...) {
        tSlotBlock = nullptr;
    }
    origin(renderContext, type, item, x, y, lightMultiplier, alphaMultiplier, scale, frame, allowAnimation, zOrder, customIconUVCoords);
    tSlotBlock = outer;
}

thread_local ItemStack const* tHandStack = nullptr; // inside ItemInHandRenderer::renderItem
thread_local std::optional<glm::mat4> tHandBase; // first person: Java's hand there, before any item's own pose
thread_local bool             tDropped = false;   // inside ItemRenderer::render (a dropped item)
// An item frame asks for its item's render call and draws it, outside renderItem: the model and
// the call it asked for, until it is drawn.
thread_local std::shared_ptr<java::HandMesh const> tFrameMesh;
thread_local ItemRenderCall const*                 tFrameCall = nullptr;
// What the game's scale for it is short of: a frame sizes a clock or a compass as 16 pixels, whatever
// its icon is, so a 3D one (an icon of 64) came out four times too large. 1 for all other items.
thread_local float                                 tFrameFit  = 1.f;

LL_TYPE_INSTANCE_HOOK(
    DroppedHook, ll::memory::HookPriority::Normal, ItemRenderer, &ItemRenderer::$render, void,
    BaseActorRenderContext& renderContext, ActorRenderData& entityRenderData
) {
    bool const outer = tDropped;
    tDropped         = true;
    origin(renderContext, entityRenderData);
    tDropped = outer;
}

std::shared_ptr<java::HandMesh const> handMeshFor(ItemStack const& item, std::shared_ptr<Snapshot const> const& snap);

bool heldFlat(ItemStack const& stack, Block const& block) {
    try {
        if (!stack.mBlock || &stack.mBlock->getBlockType() != &block.getBlockType()) return false;
        auto const snap = snapshot();
        if (!snap || snap->flatInJava.empty()) return false;
        return snap->flatInJava.contains(javaId(stack)) && blockHasRules(block.getTypeName()) && !blockHasItemShape(block.getTypeName());
    } catch (...) {
        return false;
    }
}

bool heldShaped(ItemStack const& stack, Block const& block) {
    try {
        return stack.mBlock && &stack.mBlock->getBlockType() == &block.getBlockType() && blockHasItemShape(block.getTypeName());
    } catch (...) {
        return false;
    }
}

LL_STATIC_HOOK(
    GraphicsForBlockHook, ll::memory::HookPriority::Normal, &BlockGraphics::getForBlock, BlockGraphics const*, Block const& block
) {
    BlockGraphics const* graphics = origin(block);
    // Held: a block with a 3D item shape the game would hold by its own odd shape (a lantern's:
    // scaled up and low, mostly off screen) is held as an item with the pack's model, in the
    // model's own Java pose, as item frames and dropped ones have it (the game keeps one mesh for
    // all of them: held as a block, the framed torch's mesh was drawn out of sight). Without such
    // a model it is held as a plain block, like a block in a slot; the item shape replaces the cube.
    if (tHandStack && graphics && !tSlotBlock && graphics->mBlockShape != BlockShape::Block && heldShaped(*tHandStack, block)) {
        std::memcpy(tGraphicsCopy, static_cast<void const*>(graphics), sizeof(BlockGraphics));
        auto* copy        = reinterpret_cast<BlockGraphics*>(tGraphicsCopy);
        copy->mBlockShape = handMeshFor(*tHandStack, snapshot()) ? BlockShape::CrossTexture : BlockShape::Block;
        return copy;
    }
    // Held: a block a pack reshapes whose item Java holds as a flat picture (a chain) is held
    // flat too, as the game holds a cross-shaped block (a flower): from its icon.
    if (tHandStack && graphics && !tSlotBlock && graphics->mBlockShape != BlockShape::CrossTexture && heldFlat(*tHandStack, block)) {
        std::memcpy(tGraphicsCopy, static_cast<void const*>(graphics), sizeof(BlockGraphics));
        auto* copy        = reinterpret_cast<BlockGraphics*>(tGraphicsCopy);
        copy->mBlockShape = BlockShape::CrossTexture;
        return copy;
    }
    if (!tSlotBlock || !graphics || &block != tSlotBlock || graphics->mBlockShape == BlockShape::Block) return graphics;
    std::memcpy(tGraphicsCopy, static_cast<void const*>(graphics), sizeof(BlockGraphics));
    auto* copy        = reinterpret_cast<BlockGraphics*>(tGraphicsCopy);
    copy->mBlockShape = BlockShape::Block;
    return copy;
}

// The item atlas texture, as a slot last drew a Tessera icon from it (render thread only).
// Icons Bedrock draws with its own colouring (leather armour, firework stars...) multiply the
// item's colour into the icon. A Tessera icon is already the finished picture (Java's tints
// baked in): it is drawn as it is.
LL_TYPE_INSTANCE_HOOK(
    IconBlitHook, ll::memory::HookPriority::Normal, ItemRenderer, &ItemRenderer::iconBlit, void,
    BaseActorRenderContext& renderContext, mce::TexturePtr const& texture, float x, float y, float z,
    TextureUVCoordinateSet const& coords, float w, float h, float lightMultiplier, float alphaMultiplier, int colorMultiplier,
    int secondaryColorMultiplier, float xscale, float yscale, IconBlitGlint const glint, bool const multiColor
) {
    bool ours = false;
    try {
        ours = coords.sourceFileLocation->mPath->value.find("tessera_cit_") != std::string::npos;
    } catch (...) {}
    // The pick-up "pop" (scale above 1) can stay on for a Tessera icon in the creative grid,
    // leaving a full-size picture (leather armour) spilling over its neighbours: drawn at 1.
    if (ours) xscale = std::min(xscale, 1.f), yscale = std::min(yscale, 1.f);
    if (ours)
        return origin(renderContext, texture, x, y, z, coords, w, h, lightMultiplier, alphaMultiplier, -1, -1, xscale, yscale, glint,
                      false);
    origin(renderContext, texture, x, y, z, coords, w, h, lightMultiplier, alphaMultiplier, colorMultiplier, secondaryColorMultiplier,
           xscale, yscale, glint, multiColor);
}

void realStack(InventoryItemRenderer& renderer, InventoryItemRenderer::UpdateData const& data,
               std::shared_ptr<Snapshot const> const& snap) {
    if (!data.mOwnerPropertyBag || !snap) return;
    ItemStack& shown = renderer.mItemInstance.get();
    if (shown.isNull() || !shown.mItem) return;
    if (!snap->items.contains(javaId(shown))) return;
    std::optional<ItemStack> recorded;
    ItemStack const*         real = slotStack(*data.mOwnerPropertyBag, recorded);
    if (!real || real->isNull() || real->getId() != shown.getId()) return;
    if (!real->hasSameUserData(shown) || real->mCount != shown.mCount) shown = *real;
}

LL_TYPE_INSTANCE_HOOK(
    InvUpdateHook, ll::memory::HookPriority::Normal, InventoryItemRenderer, &InventoryItemRenderer::_update, bool,
    InventoryItemRenderer::UpdateData const& data
) {
    struct InSlot {
        InSlot() { ++tSlotUpdate; }
        ~InSlot() { --tSlotUpdate; }
    } inSlot;
    // Matched block item: the slot is built as a flat stand-in item from the start (its bag
    // briefly names the stand-in), so the renderer sets up a flat item-atlas icon.
    std::string sprite;
    PropertyBag* bag = nullptr;
    std::optional<Json::Value> savedIdAux;
    auto const snap = snapshot(); // 同一槽位更新内，匹配、透明判定和栈修正必须使用同一代。
    std::unique_ptr<CompoundTag> enchants;
    try {
        sprite = blockItemSprite(data, snap, enchants);
        bool const was = isStandIn(this->mItemInstance.get());
        if (!sprite.empty() && standInIdAux() != 0) {
            bag = const_cast<PropertyBag*>(data.mOwnerPropertyBag);
            auto& json = bag->mJsonValue.get();
            savedIdAux = json["#item_id_aux"];
            json["#item_id_aux"] = Json::Value(standInIdAux());
            if (!was) this->mCachedProperties.get().mCacheVersion = -0x7151;
        } else if (was) {
            forgetStandIn(this->mItemInstance.get());
            this->mCachedProperties.get().mCacheVersion = -0x7151;
        }
    } catch (...) {
        sprite.clear();
    }
    auto r = origin(data);
    try {
        if (bag && savedIdAux) {
            bag->mJsonValue.get()["#item_id_aux"] = *savedIdAux;
            ItemStack& shown = this->mItemInstance.get();
            markStandIn(shown, sprite);
            if (enchants ? !shown.isEnchanted() : bool(shown.mUserData)) shown.mUserData = std::move(enchants);
        } else realStack(*this, data, snap);
    } catch (...) {}
    return r;
}

LL_TYPE_INSTANCE_HOOK(
    GuiItemNewHook, ll::memory::HookPriority::Normal, ItemRenderer, &ItemRenderer::renderGuiItemNew, void,
    BaseActorRenderContext& renderContext, ItemStack const& item, int frame, float x, float y, bool renderEnchantmentFoil,
    float transparency, float lightMultiplier, float scale, int zOrder
) {
    ++tGuiItemNew;
    try {
        origin(renderContext, item, frame, x, y, renderEnchantmentFoil, transparency, lightMultiplier, scale, zOrder);
    } catch (...) {
        --tGuiItemNew;
        throw;
    }
    --tGuiItemNew;
}

LL_TYPE_INSTANCE_HOOK(
    ItemIconHook, ll::memory::HookPriority::Normal, Item, &Item::$getIconInfo, ResolvedItemIconInfo,
    ItemStackBase const& stack, int frame, bool inInventoryPane
) {
    auto icon = origin(stack, frame, inInventoryPane);
    try {
        apply(*this, stack, icon, "Item", frame, inInventoryPane);
    } catch (...) {}
    return icon;
}

LL_TYPE_INSTANCE_HOOK(
    BlockItemIconHook, ll::memory::HookPriority::Normal, BlockItem, &BlockItem::$getIconInfo, ResolvedItemIconInfo,
    ItemStackBase const& stack, int frame, bool inInventoryPane
) {
    auto icon = origin(stack, frame, inInventoryPane);
    try {
        apply(*this, stack, icon, "BlockItem", frame, inInventoryPane);
    } catch (...) {}
    return icon;
}

LL_TYPE_INSTANCE_HOOK(
    ArmorIconHook, ll::memory::HookPriority::Normal, HumanoidArmorItem, &HumanoidArmorItem::$getIconInfo,
    ResolvedItemIconInfo, ItemStackBase const& stack, int frame, bool inInventoryPane
) {
    auto icon = origin(stack, frame, inInventoryPane);
    try {
        apply(*this, stack, icon, "Armor", frame, inInventoryPane);
    } catch (...) {}
    return icon;
}

// Item classes that override getIconInfo with an unexported function (potions, bows,
// compasses, data-driven items...): their override is found in the item's vtable and hooked
// directly. The slot index comes from the game's own virtual call (offset 0x3a8).
constexpr size_t kIconSlot = 0x3a8 / sizeof(void*);
constexpr int    kThunks   = 48;
void*            gIconOrigins[kThunks]{};
void*            gIconTargets[kThunks]{};
int              gIconUsed = 0;
std::mutex       gIconMutex;
std::set<void*>  gIconCovered; // getIconInfo implementations already hooked

struct IconThunk {
    using Fn = ResolvedItemIconInfo (IconThunk::*)(ItemStackBase const&, int, bool) const;
    template <int N>
    ResolvedItemIconInfo call(ItemStackBase const& stack, int frame, bool pane) const {
        Fn   fn;
        void* o = gIconOrigins[N];
        static_assert(sizeof(Fn) == sizeof(void*));
        std::memcpy(&fn, &o, sizeof(o));
        auto icon = (this->*fn)(stack, frame, pane);
        try {
            apply(*reinterpret_cast<Item const*>(this), stack, icon, "vtable", frame, pane);
        } catch (...) {}
        return icon;
    }
};

template <int... N>
std::array<void*, sizeof...(N)> makeThunks(std::integer_sequence<int, N...>) {
    std::array<void*, sizeof...(N)> out{};
    int                             i = 0;
    ((void)[&] {
        auto  fn = &IconThunk::call<N>;
        void* p;
        std::memcpy(&p, &fn, sizeof(p));
        out[size_t(i++)] = p;
    }(), ...);
    return out;
}
std::array<void*, kThunks> const& thunks() {
    static auto const t = makeThunks(std::make_integer_sequence<int, kThunks>{});
    return t;
}

// The function an import thunk (jmp [rip+0]; dq target) leads to.
void* follow(void* p) {
    auto const* b = static_cast<unsigned char const*>(p);
    if (b && b[0] == 0xFF && b[1] == 0x25 && b[2] == 0 && b[3] == 0 && b[4] == 0 && b[5] == 0) {
        void* t;
        std::memcpy(&t, b + 6, sizeof(t));
        return t;
    }
    return p;
}

// The slot is checked once against the exported base implementation, as colorSlotChecked() does.
bool iconSlotChecked() {
    static bool const ok = [] {
        try {
            void* const base = follow(ll::memory::resolveIdentifier(&Item::$getIconInfo));
            for (char const* name : {"minecraft:diamond", "minecraft:stick", "minecraft:iron_ingot", "minecraft:flint"}) {
                ItemStack probe;
                probe.reinit(name, 1, 0);
                if (probe.isNull() || !probe.mItem) continue;
                void* const* vt = *reinterpret_cast<void* const* const*>(probe.mItem.get());
                if (follow(vt[kIconSlot]) == base) return true;
            }
        } catch (...) {}
        if (gLog) gLog->warn("CIT: Item::getIconInfo slot not confirmed; items with an icon function of their own keep the game's icons");
        return false;
    }();
    return ok;
}

void coverItem(Item const& item, std::string const& name) {
    if (!iconSlotChecked()) return;
    void* const* vt = *reinterpret_cast<void* const* const*>(&item);
    void*        fn = vt[kIconSlot];
    std::lock_guard lock(gIconMutex);
    if (gIconCovered.empty()) { // the ones hooked by name
        gIconCovered.insert(follow(ll::memory::resolveIdentifier(&Item::$getIconInfo)));
        gIconCovered.insert(follow(ll::memory::resolveIdentifier(&BlockItem::$getIconInfo)));
        gIconCovered.insert(follow(ll::memory::resolveIdentifier(&HumanoidArmorItem::$getIconInfo)));
    }
    if (gIconCovered.contains(fn)) return;
    if (gIconUsed >= kThunks) {
        if (gLog) gLog->warn("CIT: no room to hook the icon function of {}", name);
        return;
    }
    int const n = gIconUsed;
    if (ll::memory::hook(fn, thunks()[size_t(n)], &gIconOrigins[n], ll::memory::HookPriority::Normal) != 0) {
        if (gLog) gLog->warn("CIT: hooking the icon function of {} failed", name);
        gIconCovered.insert(fn); // do not retry
        return;
    }
    gIconTargets[n] = fn;
    ++gIconUsed;
    gIconCovered.insert(fn);
    if (gLog) gLog->info("CIT: {} draws its icon with its own function; hooked it", name);
}

void uncoverAll() {
    std::lock_guard lock(gIconMutex);
    for (int i = 0; i < gIconUsed; ++i) ll::memory::unhook(gIconTargets[i], thunks()[size_t(i)]);
    gIconUsed = 0;
    gIconCovered.clear();
}

// The colour Bedrock multiplies into a held item (leather armour's dye, a firework star's
// colour): Item::getColor, unexported, overridden per class. A held item shown with a Tessera
// icon (a finished picture) is drawn uncoloured; worn armour keeps its colour (only while
// ItemInHandRenderer::renderItem runs).
constexpr size_t kColorSlot   = 73;
constexpr int    kColorThunks = 24;
void*            gColorOrigins[kColorThunks]{};
void*            gColorTargets[kColorThunks]{};
int              gColorUsed = 0;
std::set<void*>  gColorCovered;

struct ColorThunk {
    using Fn = mce::Color (ColorThunk::*)(CompoundTag const*, ItemDescriptor const&) const;
    template <int N>
    mce::Color call(CompoundTag const* userData, ItemDescriptor const& descriptor) const {
        Fn    fn;
        void* o = gColorOrigins[N];
        std::memcpy(&fn, &o, sizeof(o));
        try {
            if (tHandStack && !matchSprite(*tHandStack, snapshot()).empty()) return mce::Color(1.f, 1.f, 1.f, 1.f);
        } catch (...) {}
        return (this->*fn)(userData, descriptor);
    }
};
template <int... N>
std::array<void*, sizeof...(N)> makeColorThunks(std::integer_sequence<int, N...>) {
    std::array<void*, sizeof...(N)> out{};
    int                             i = 0;
    ((void)[&] {
        auto  fn = &ColorThunk::call<N>;
        void* p;
        std::memcpy(&p, &fn, sizeof(p));
        out[size_t(i++)] = p;
    }(), ...);
    return out;
}
std::array<void*, kColorThunks> const& colorThunks() {
    static auto const t = makeColorThunks(std::make_integer_sequence<int, kColorThunks>{});
    return t;
}
// The slot is checked once against the exported base implementation on a plain item.
bool colorSlotChecked() {
    static int const ok = [] {
        try {
            void* const base = follow(ll::memory::resolveIdentifier(&Item::$getColor));
            for (char const* name : {"minecraft:diamond", "minecraft:stick", "minecraft:iron_ingot", "minecraft:flint"}) {
                ItemStack probe;
                probe.reinit(name, 1, 0);
                if (probe.isNull() || !probe.mItem) continue;
                void* const* vt = *reinterpret_cast<void* const* const*>(probe.mItem.get());
                if (follow(vt[kColorSlot]) == base) return 1;
            }
        } catch (...) {}
        if (gLog) gLog->warn("CIT: Item::getColor slot not confirmed; held items keep the game's colouring");
        return 0;
    }();
    return ok != 0;
}

void coverColor(Item const& item) {
    if (!colorSlotChecked()) return;
    void* const* vt = *reinterpret_cast<void* const* const*>(&item);
    void*        fn = vt[kColorSlot];
    std::lock_guard lock(gIconMutex);
    if (gColorCovered.contains(fn) || gColorUsed >= kColorThunks) return;
    gColorCovered.insert(fn);
    int const n = gColorUsed;
    if (ll::memory::hook(fn, colorThunks()[size_t(n)], &gColorOrigins[n], ll::memory::HookPriority::Normal) != 0) return;
    gColorTargets[n] = fn;
    ++gColorUsed;
}
void uncoverColors() {
    std::lock_guard lock(gIconMutex);
    for (int i = 0; i < gColorUsed; ++i) ll::memory::unhook(gColorTargets[i], colorThunks()[size_t(i)]);
    gColorUsed = 0;
    gColorCovered.clear();
}

// While packs reload in the world the block entity renderers are gone for a moment (Engine.cpp makes
// them anew). Placed blocks are then skipped by the game, but a held one is drawn without a check: a crash.
bool rendererGone(ItemStack const& item) {
    Block const* const block = item.mBlock;
    if (!block || block->getBlockType().getBlockEntityType() == BlockActorType::Undefined) return false;
    auto const client = ll::service::getClientInstance();
    return client && !(*client->getBlockEntityRenderDispatcher().mRenderers)[BlockActorRendererId::Skull];
}

// Java's first-person hand, from the player's eye (blocks): the right one; the left one is its mirror.
constexpr glm::vec3 kJavaHand{0.56f, -0.52f, -0.72f};
thread_local bool   tFirstPerson = false; // inside ItemInHandRenderer::renderFirstPerson

MatrixStack& worldStack(BaseActorRenderContext& renderContext) {
    ScreenContext& screen = renderContext.mScreenContext;
    mce::Camera&   camera = screen.camera;
    return camera.worldMatrixStack;
}

// The main hand as the game has it at this moment, swinging, eating and changing items included. The
// game's hand is Java's, then turned by 45 degrees (a rod by 225) and made 0.4 as large for a block;
// that is taken back here. An item posed from its own JSON comes before the hand's place.
std::optional<glm::mat4> handBase(BaseActorRenderContext& renderContext, ItemStack const& item, bool beforeHand) {
    if (!tFirstPerson) return std::nullopt;
    MatrixStack& stack = worldStack(renderContext);
    if (stack.stack->empty()) return std::nullopt;
    glm::mat4 const now = stack.stack->back()._m.get();
    if (beforeHand) return glm::translate(now, kJavaHand);
    float const turn = item.mItem && item.mItem->mIsMirroredArt ? 225.f : 45.f;
    return glm::scale(glm::rotate(now, glm::radians(-turn), glm::vec3(0.f, 1.f, 0.f)), glm::vec3(2.5f));
}

LL_TYPE_INSTANCE_HOOK(
    HandItemHook, ll::memory::HookPriority::Normal, ItemInHandRenderer, &ItemInHandRenderer::renderItem, void,
    BaseActorRenderContext& renderContext, Actor& entity, ItemStack const& item, bool posAndRotSetByJSON, ItemContextFlags itemFlags,
    bool useMatrixAsIs, bool renderingMainHand
) {
    if (rendererGone(item)) return;
    ItemStack const* const outer = tHandStack;
    tHandStack                   = &item;
    auto const outerBase         = tHandBase;
    tHandBase                    = handBase(renderContext, item, useMatrixAsIs);
    origin(renderContext, entity, item, posAndRotSetByJSON, itemFlags, useMatrixAsIs, renderingMainHand);
    tHandBase  = outerBase;
    tHandStack = outer;
}

// Held items: the game builds an item's held mesh from its icon picture, a box per pixel
// (ItemInHandRenderer::_tessellateTextureItem -> TextureTessellator::tessellate, both unexported,
// found by their first 64 bytes in 1.26.60). For an icon drawn from a model with elements the
// boxes are swapped for the model itself, cut the same way (one colour per texel quad, the
// game's own normals and lighting), so it is held, dropped and framed as a real 3D model.
constexpr std::string_view kTexItemSig =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC D8 01 00 00 48 8D AC 24 80 00 00 00 44 0F 29 85 40 01 00 00 "
    "0F 29 BD 30 01 00 00 0F 29 B5 20 01 00 00 48 C7 85 18 01 00 00 FE FF FF FF 4C 89 CF 48";
constexpr std::string_view kTexTessSig =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC 48 02 00 00 48 8D AC 24 80 00 00 00 44 0F 29 BD B0 01 00 00 "
    "44 0F 29 B5 A0 01 00 00 44 0F 29 AD 90 01 00 00 66 44 0F 7F A5 80 01 00 00 66 44 0F 7F";
using TexItemFn = void (*)(BaseActorRenderContext&, TextureTessellator&, Mob*, ItemStack const&, int, ushort&, ushort&);
using TexTessFn = void (*)(TextureTessellator*, Tessellator&, uchar const*, uchar const*, uchar const*, ushort, ushort, void const*);
TexItemFn gTexItemOrigin = nullptr;
TexTessFn gTexTessOrigin = nullptr;
void*     gTexItemTarget = nullptr;
void*     gTexTessTarget = nullptr;
thread_local java::HandMesh const* tHandMesh = nullptr; // the mesh for the item being built
thread_local java::HeldPose const* tFlatPose = nullptr; // or, for a flat item, where Java holds it
// 16 / icon size of each held mesh (by its HandMesh or HeldPose) as it was built (render thread
// only, as both users are).
std::unordered_map<void const*, float> gHandScale;

// What a Java pack makes of a stack in the hand (render thread: reads the snapshot only): the mesh of a
// model with elements, or where Java holds a flat item; neither when its look is not a pack's.
struct HeldLook {
    std::shared_ptr<java::HandMesh const> mesh;
    std::shared_ptr<java::HeldPose const> flat;
    uint32_t                              iconSize = 16; // the mesh's
};
HeldLook heldLook(ItemStack const& item, std::shared_ptr<Snapshot const> const& snap, int useFrame = 0) {
    if (!snap || (snap->handMeshes.empty() && snap->heldPoses.empty())) return {};
    try {
        auto const sprite = matchSprite(item, snap, nullptr, false, false, -1, useFrame);
        if (sprite.empty()) return {};
        if (auto const it = snap->handMeshes.find(sprite); it != snap->handMeshes.end()) {
            auto const size = snap->handIconSize.find(sprite);
            return {it->second, nullptr, size != snap->handIconSize.end() ? size->second : 16};
        }
        if (auto const it = snap->heldPoses.find(sprite); it != snap->heldPoses.end()) return {nullptr, it->second};
    } catch (...) {}
    return {};
}
std::shared_ptr<java::HandMesh const> handMeshFor(ItemStack const& item, std::shared_ptr<Snapshot const> const& snap) {
    return heldLook(item, snap).mesh;
}

void texItemDetour(BaseActorRenderContext& ctx, TextureTessellator& tt, Mob* mob, ItemStack const& item, int frame, ushort& h, ushort& w) {
    auto const look = heldLook(item, snapshot(), frame);
    tHandMesh       = look.mesh.get();
    tFlatPose       = look.flat.get();
    tRampIcon       = look.mesh != nullptr && gRampSprite.load();
    if (tRampIcon) tRampName = std::format("{}_{}", kAlphaSprite, look.iconSize);
    try {
        gTexItemOrigin(ctx, tt, mob, item, frame, h, w);
    } catch (...) {
        tHandMesh = nullptr, tFlatPose = nullptr, tRampIcon = false;
        throw;
    }
    tHandMesh = nullptr, tFlatPose = nullptr, tRampIcon = false;
}

void texTessDetour(TextureTessellator* self, Tessellator& tess, uchar const* color, uchar const* mers, uchar const* normals, ushort width,
                   ushort height, void const* params) {
    gTexTessOrigin(self, tess, color, mers, normals, width, height, params); // begins the tessellator (inlined)
    if (tFlatPose) gHandScale[tFlatPose] = 16.f / float(std::max<int>({width, height, 1}));
    if (!tHandMesh) return;
    // Take back the boxes it just built (it started from an empty tessellator) and put the
    // model's quads in their place, in the same form.
    auto&        md    = tess.mMeshData.get();
    size_t const n     = md.mPositions->size();
    bool const   plain = tess.mTessellating && tess.mCount == n && md.mIndices->empty() && md.mColors->size() == n && md.mNormals->size() == n &&
                       md.mTextureUVs[0]->size() == n && md.mTextureUVs[1]->empty() && md.mTextureUVs[2]->empty() && md.mPBRTextureIndices->empty() &&
                       md.mMERS->empty() && md.mTangents->empty() && md.mBoneId0s->empty() && md.mGeoType->empty() && tess.mCurQuadVertex == 0;
    if (!plain) { // not the form expected: keep the game's
        static std::atomic<bool> told{false};
        if (!told.exchange(true) && gLog) gLog->warn("CIT: held-item mesh not in the expected form; 3D item models are held flat");
        return;
    }
    // Shaders read the atlas at each vertex's place and work out the surface's directions from
    // how that place changes across it (iterationT: albedo = texture x colour, alpha from the
    // texture; parallax and normals from the texture's maps). The boxes just built are the
    // white sprite's texels (tRampIcon): a model quad points at the texel holding its alpha,
    // spread a little inside it so the place changes across the quad but never leaves the
    // texel. The sprite has no shader maps.
    std::array<glm::vec2, 256> rampUv{};
    std::array<bool, 256>      rampHas{};
    for (size_t i = 0; i < n; ++i) {
        uint32_t const a = (*md.mColors)[i] >> 24;
        rampUv[a] = (*md.mTextureUVs[0])[i], rampHas[a] = true;
    }
    glm::vec2 texel{0.f, 0.f}; // one texel of the sprite, in atlas units
    for (uint32_t a = 1; a + 17 < 256 && (texel.x == 0.f || texel.y == 0.f); ++a) {
        if (texel.x == 0.f && a % 16 != 15 && rampHas[a] && rampHas[a + 1]) texel.x = std::abs(rampUv[a + 1].x - rampUv[a].x);
        if (texel.y == 0.f && rampHas[a] && rampHas[a + 16]) texel.y = std::abs(rampUv[a + 16].y - rampUv[a].y);
    }
    bool const ramp = tRampIcon && rampHas[255] && texel.x > 0.f && texel.y > 0.f;
    if (tRampIcon && !ramp) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true) && gLog) gLog->warn("CIT: the white sprite did not come back as expected; held 3D items may look wrong under shaders");
    }
    md.mPositions->clear();
    md.mColors->clear();
    md.mNormals->clear();
    md.mTextureUVs[0]->clear();
    tess.mQuadInfoList->clear();
    tess.mFaceCenterAccumulator.get() = Vec3{0.f, 0.f, 0.f};
    tess.mCount = 0;
    // The game's units are the icon's pixels; the mesh is made for 16.
    float const k = float(std::max(width, height)) / 16.f;
    gHandScale[tHandMesh] = 1.f / k; // for its poses (addHandPose)
    for (auto const& q : tHandMesh->quads)
        for (size_t c = 0; c < 4; ++c) {
            tess.mNextColor.get()  = q.color;
            tess.mNextNormal.get() = glm::vec4(q.normal[0], q.normal[1], q.normal[2], 0.f);
            if (ramp) {
                uint32_t a = q.color >> 24;
                while (a < 255 && !rampHas[a]) ++a; // every alpha has its texel; just in case
                static constexpr float kCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
                tess.mNextUV[0].get() = rampUv[a] + glm::vec2(kCorner[c][0] * 0.25f * texel.x, kCorner[c][1] * 0.25f * texel.y);
            } else tess.mNextUV[0].get() = glm::vec2(0.f, 0.f);
            tess.vertex(q.pos[c * 3] * k, q.pos[c * 3 + 1] * k, q.pos[c * 3 + 2] * k);
        }
}

// The game keeps every held mesh it built (ItemInHandRenderer::mRenderObjects) under a key of the
// item, its icon frame and a hash of its own, not under what a pack shows for this very stack: two
// tools told apart by name, enchantment or damage shared the first one's mesh. The look is mixed
// into that hash, so each has its own. All seven places that look a mesh up make their key here
// (ItemInHandRenderFrameId's constructor, unexported, found by its first 64 bytes in 1.26.60).
constexpr std::string_view kHeldKeySig =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC C8 00 00 00 48 8D AC 24 80 00 00 00 48 C7 45 40 FE FF FF FF "
    "45 89 CE 4C 89 C3 48 89 D7 48 89 CE 48 C7 41 10 00 00 00 00 C6 41 18 00 45 31 FF 80 7A";
struct HeldKey {
    uint32_t item;
    uint32_t loaded; // a crossbow's arrow or rocket
    bool     charged;
    uint8_t  frame;
    uint64_t look; // 0 for most items
    bool     flag;
};
static_assert(offsetof(HeldKey, frame) == 0x9 && offsetof(HeldKey, look) == 0x10 && offsetof(HeldKey, flag) == 0x18);
using HeldKeyFn = HeldKey* (*)(HeldKey*, ItemStack const&, Mob*, int);
HeldKeyFn gHeldKeyOrigin = nullptr;
void*     gHeldKeyTarget = nullptr;

// The game keeps a held mesh until its key changes. Mixed into every key: the count of changes to what
// the meshes are made of.
std::atomic<uint64_t> gPictures{0};

HeldKey* heldKeyDetour(HeldKey* key, ItemStack const& item, Mob* mob, int frame) {
    HeldKey* const out = gHeldKeyOrigin(key, item, mob, frame);
    try {
        if (auto const sprite = matchSprite(item, snapshot(), nullptr, false, false, -1, key->frame); !sprite.empty()) {
            uint64_t h = 14695981039346656037ull;
            for (unsigned char const c : sprite) h = (h ^ c) * 1099511628211ull;
            key->look ^= h;
        }
    } catch (...) {}
    key->look ^= gPictures.load(std::memory_order_relaxed) * 0x9E3779B97F4A7C15ull;
    return out;
}

// Swords, tools and the mace: the game holds them as tools (Item::isHandEquipped).
bool handEquipped(ItemStack const& item) {
    try {
        return item.mItem && item.mItem->isHandEquipped();
    } catch (...) {
        return false;
    }
}
// First person holds items elsewhere than third person; told apart by
// ItemInHandRenderer::renderFirstPerson. The off hand is held from the matrix it starts with.
thread_local std::optional<glm::mat4> tEye;
LL_TYPE_INSTANCE_HOOK(
    FirstPersonHook, ll::memory::HookPriority::Normal, ItemInHandRenderer, &ItemInHandRenderer::renderFirstPerson, void,
    BaseActorRenderContext& renderContext, Matrix const& prevProj, ItemContextFlags itemFlags
) {
    bool const   outer    = tFirstPerson;
    auto const   outerEye = tEye;
    MatrixStack& stack    = worldStack(renderContext);
    tFirstPerson          = true;
    if (stack.stack->empty()) tEye.reset();
    else tEye = stack.stack->back()._m.get();
    origin(renderContext, prevProj, itemFlags);
    tFirstPerson = outer;
    tEye         = outerEye;
}

// The model's own ground (or framed, or tool's) pose, added to the matrix it is drawn with. The mesh is in the
// icon's own pixels there; scale is 16 / icon size, as when the mesh was built.
bool addHandPose(Matrix& wm, std::array<float, 16> const& pose, float scale) {
    if (!(scale > 1.f / 256 && scale <= 16.f)) return false;
    glm::mat4 m;
    std::memcpy(&m, pose.data(), sizeof(m));
    m[3]         = glm::vec4(glm::vec3(m[3]) / scale, 1.f);
    wm._m.get() = wm._m.get() * glm::mat4x4(m);
    return true;
}

// First person: where Java holds a stack in the main or the off hand, from that hand, when its look
// comes from a Java pack and its mesh was built from the item's picture (texTessDetour): a block item
// the game draws as a block keeps the game's pose, as does everything without a pack.
std::optional<glm::mat4> heldPlace(ItemStack const& item, glm::mat4 const& hand, bool left) {
    auto const look = heldLook(item, snapshot());
    if (!look.mesh && !look.flat) return std::nullopt;
    auto const built = gHandScale.find(look.mesh ? static_cast<void const*>(look.mesh.get()) : look.flat.get());
    if (built == gHandScale.end()) return std::nullopt;
    java::HeldPose const& pose = look.mesh ? look.mesh->held : *look.flat;
    glm::mat4             m;
    std::memcpy(&m, (left ? pose.left : pose.right).data(), sizeof(m));
    return glm::scale(hand * m, glm::vec3(built->second)); // the mesh is in the icon's own pixels
}

LL_TYPE_INSTANCE_HOOK(
    ItemPoseHook, ll::memory::HookPriority::Normal, ItemInHandRenderer, &ItemInHandRenderer::_applyDefaultItemTransforms, void,
    MatrixStack::MatrixStackRef& worldMatrix, ItemStack const& item, bool isInHandItem, BlockType const* blockType, BlockShape blockShape,
    ItemRenderCall const* renderObjectCall, float heldItemScale, bool posAndRotSetByJSON
) {
    origin(worldMatrix, item, isInHandItem, blockType, blockShape, renderObjectCall, heldItemScale, posAndRotSetByJSON);
    if (!isInHandItem && tDropped) {
        // A dropped item: from the mesh's place (third person) to the model's Java ground pose.
        if (auto const mesh = handMeshFor(item, snapshot()))
            if (auto const built = gHandScale.find(mesh.get()); built != gHandScale.end())
                addHandPose(*worldMatrix.mat, mesh->ground, built->second);
        return;
    }
    // Third person: the game holds a tool turned and larger than the flat item the mesh was placed
    // for. First person is RenderObjectHook's.
    if (!isInHandItem || tFirstPerson || !handEquipped(item)) return;
    if (auto const mesh = handMeshFor(item, snapshot()))
        if (auto const built = gHandScale.find(mesh.get()); built != gHandScale.end())
            addHandPose(*worldMatrix.mat, mesh->toolThird, built->second);
}

// Every held mesh is drawn from here: in first person its place becomes Java's, whichever way the
// game posed it (the default transforms, or the item's own JSON: an apple, the brewing stand).
LL_TYPE_INSTANCE_HOOK(
    RenderObjectHook, ll::memory::HookPriority::Normal, ItemInHandRenderer, &ItemInHandRenderer::renderObject, void,
    BaseActorRenderContext& renderContext, ItemRenderCall const& renderObject, dragon::RenderMetadata const& renderMetadata,
    ItemContextFlags itemFlags
) {
    std::optional<glm::mat4> saved;
    Matrix*                  top = nullptr;
    if (!tHandStack && !tDropped && tFrameCall == &renderObject) {
        // An item frame: from the mesh's place (third person) to the model's Java frame pose.
        auto const built = tFrameMesh ? gHandScale.find(tFrameMesh.get()) : gHandScale.end();
        if (built != gHandScale.end() || tFrameFit != 1.f) {
            MatrixStack& stack = worldStack(renderContext);
            if (!stack.stack->empty()) {
                top   = &stack.stack->back();
                saved = top->_m.get();
                glm::mat4x4& m = top->_m.get();
                for (int c = 0; c < 3; ++c) m[c] *= tFrameFit;
                if (built != gHandScale.end()) addHandPose(*top, tFrameMesh->framed, built->second);
                stack._isDirty = true;
            }
        }
        tFrameMesh.reset();
        tFrameCall = nullptr;
    }
    if (tFirstPerson && !top) {
        std::optional<glm::mat4> place;
        if (tHandStack) {
            if (tHandBase) place = heldPlace(*tHandStack, *tHandBase, false);
        } else if (tEye) {
            // The off hand: the game draws it from here alone (not through renderItem).
            auto const client = ll::service::getClientInstance();
            if (auto* player = client ? client->getLocalPlayer() : nullptr)
                if (ItemStack const& item = player->getOffhandSlot(); !item.isNull())
                    place = heldPlace(item, glm::translate(*tEye, kJavaHand * glm::vec3(-1.f, 1.f, 1.f)), true);
        }
        if (MatrixStack& stack = worldStack(renderContext); place && !stack.stack->empty()) {
            top            = &stack.stack->back();
            saved          = top->_m.get();
            top->_m.get()  = *place;
            stack._isDirty = true;
        }
    }
    origin(renderContext, renderObject, renderMetadata, itemFlags);
    if (saved) top->_m.get() = *saved;
}


LL_TYPE_INSTANCE_HOOK(
    FrameCallHook, ll::memory::HookPriority::Normal, ItemInHandRenderer, &ItemInHandRenderer::getRenderCallAtFrame, ItemRenderCall const&,
    BaseActorRenderContext& renderContext, ItemStack const& item, int frame
) {
    auto const& call = origin(renderContext, item, frame);
    if (!tHandStack && !tDropped) {
        auto const snap = snapshot();
        tFrameMesh      = handMeshFor(item, snap);
        tFrameFit       = 1.f;
        try {
            if (snap && item.mItem && isDial(item.getTypeName()))
                if (auto const size = snap->iconSize.find(matchSprite(item, snap, nullptr, false)); size != snap->iconSize.end())
                    tFrameFit = 16.f / float(size->second);
        } catch (...) {}
        tFrameCall = tFrameMesh || tFrameFit != 1.f ? &call : nullptr;
    }
    return call;
}

bool gInstalled = false;

} // namespace

void picturesChanged() { gPictures.fetch_add(1, std::memory_order_relaxed); }

std::shared_ptr<java::HandMesh const> itemModel(ItemStack const& stack) {
    try {
        return handMeshFor(stack, snapshot());
    } catch (...) {
        return nullptr;
    }
}

// One model of an item definition drawn as an icon: the pack's model, or for "item/x" with no
// model in the pack, the pack's texture item/x as a flat item (as Java's default models do).
std::optional<java::Image> definitionModelIcon(javapacks::ItemSession& session, std::string const& spec) {
    auto const sp = itemdef::splitSpec(spec);
    // Flat models as their layers, models with elements as Java's inventory view of them.
    if (session.info(sp.model).found) return session.icon(sp.model, sp.tints, false);
    std::string ns = "minecraft", path = sp.model;
    if (auto c = path.find(':'); c != std::string::npos) ns = path.substr(0, c), path = path.substr(c + 1);
    std::string const tex = "assets/" + ns + "/textures/" + path + ".png";
    if (!session.read(tex)) return std::nullopt;
    return session.texture(tex);
}

// A vanilla definition's outcome is drawn only when the pack changes how it looks: every
// model flat (or a 3D item model the pack itself ships), and at least one of them touched.
bool vanillaOutcomeTouched(javapacks::ItemSession& session, itemdef::ModelSet const& set) {
    bool touched = false;
    for (auto const& spec : set) {
        auto        model = itemdef::splitSpec(spec).model;
        auto const  info  = session.info(model);
        if (!info.found) return false;
        if (model.starts_with("minecraft:")) model = model.substr(10);
        if (!info.flat && !(info.ownModel && model.starts_with("item/"))) return false;
        touched |= info.touched;
    }
    return touched;
}

java::Image stackLayers(std::vector<java::Image> const& layers) {
    int size = 16;
    for (auto const& l : layers) size = std::max(size, l.width);
    java::Image out;
    out.width = out.height = size;
    out.pixels.assign(size_t(size) * size_t(size), 0u);
    for (auto const& l : layers) {
        int const sc = std::max(1, size / std::max(1, l.width));
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                int const sx = x / sc, sy = y / sc;
                if (sx >= l.width || sy >= l.height) continue;
                uint32_t const src = l.at(sx, sy);
                uint32_t const a   = src >> 24;
                if (a == 0) continue;
                uint32_t& dst = out.pixels[size_t(y) * size_t(size) + size_t(x)];
                if (a == 255 || (dst >> 24) == 0) dst = src;
                else {
                    auto mix = [&](int sh) {
                        uint32_t const sv = (src >> sh) & 0xFF, dv = (dst >> sh) & 0xFF;
                        return ((sv * a + dv * (255 - a)) / 255) << sh;
                    };
                    dst = mix(0) | mix(8) | mix(16) | (std::max(a, dst >> 24) << 24);
                }
            }
    }
    return out;
}

// A model set as one held-item mesh, when every model in it has elements (flat ones are left to
// the game, which builds them from the icon as it does for its own items).
std::shared_ptr<java::HandMesh const> handMeshOf(javapacks::ItemSession& session, itemdef::ModelSet const& set) {
    auto out = std::make_shared<java::HandMesh>();
    bool first = true;
    for (auto const& spec : set) {
        auto const sp = itemdef::splitSpec(spec);
        auto       m  = session.handMesh(sp.model, sp.tints);
        if (!m) return nullptr;
        if (first) *out = std::move(*m); // the first model's poses
        else {
            out->quads.insert(out->quads.end(), m->quads.begin(), m->quads.end());
            out->model.insert(out->model.end(), m->model.begin(), m->model.end());
        }
        first = false;
    }
    if (out->quads.empty()) return nullptr;
    return out;
}

// The present Java name of an item a pack names by a former one (scute, chain) or by Bedrock's.
std::string canonical(std::string const& item) {
    auto const ids = itemids::fromJava(item);
    if (ids.empty()) return item; // nothing on Bedrock is it
    return itemids::toJava(ids.front().id, ids.front().aux).value_or(item);
}

// A set of models drawn: its icon, the icon's shader maps and the held model.
struct Drawn {
    bool                                  ok = false, solid = false, seeThrough = false;
    std::string                           icon, normal, specular; // PNG; the maps empty when it has none
    int                                   size = 0;
    std::shared_ptr<java::HandMesh const> mesh;
    std::shared_ptr<java::HeldPose const> pose; // a flat one's
};

// Models are read and drawn on several threads, each with a session of its own (what it reads
// is kept there); the first is the caller's.
class Sessions {
public:
    explicit Sessions(javapacks::ItemSession& session) : mFirst(session), mOthers(javapacks::bakeThreads()) {}
    unsigned count() const { return unsigned(mOthers.size()); }
    javapacks::ItemSession& of(unsigned worker) {
        if (worker == 0) return mFirst;
        auto& other = mOthers[worker];
        if (!other) other = std::make_unique<javapacks::ItemSession>(mFirst.another());
        return *other;
    }

private:
    javapacks::ItemSession&                              mFirst;
    std::vector<std::unique_ptr<javapacks::ItemSession>> mOthers;
};

using SpecIcons = std::map<std::string, std::optional<java::Image>>; // model spec -> icon

Drawn drawOutcome(javapacks::ItemSession& session, itemdef::ModelSet const& set, SpecIcons& icons) {
    Drawn                    out;
    std::vector<java::Image> layers;
    for (auto const& m : set) {
        auto const info = session.info(itemdef::splitSpec(m).model);
        out.solid |= info.found && !info.flat;
        auto it = icons.find(m);
        if (it == icons.end()) it = icons.emplace(m, definitionModelIcon(session, m)).first;
        if (!it->second) return out;
        layers.push_back(*it->second);
    }
    java::Image const icon = stackLayers(layers);
    out.icon = java::encodePng(icon);
    out.size = std::max(icon.width, icon.height);
    // Shader maps (labPBR) of a flat one-model icon, for shader mods and the game's
    // texture sets (as blocks have).
    if (set.size() == 1 && !out.solid)
        if (auto pbr = session.flatPbr(itemdef::splitSpec(set.front()).model)) {
            out.normal   = java::encodePng(pbr->first);
            out.specular = java::encodePng(pbr->second);
        }
    // (A few such pixels, a soft edge on a flower, may be drawn solid.)
    size_t half = 0, shown = 0;
    for (uint32_t const p : icon.pixels) shown += (p >> 24) > 0, half += (p >> 24) > 0 && (p >> 24) < 255;
    out.seeThrough = half * 10 > shown;
    out.mesh       = handMeshOf(session, set);
    if (!out.solid && !set.empty()) // the first model's pose, likewise
        if (auto pose = session.heldPose(itemdef::splitSpec(set.front()).model)) out.pose = std::make_shared<java::HeldPose const>(*pose);
    out.ok         = true;
    return out;
}

void collectDefinitions(javapacks::ItemSession& session, Sessions& sessions, Snapshot& snap, std::vector<ctm::Sprite>& sprites) {
    std::set<std::string> files;
    for (auto const& path : folderpacks::current()->list("assets/minecraft/items/"))
        if (path.ends_with(".json")) files.insert(path);
    struct Entry {
        std::string                    path;
        bool                           vanilla;
        std::optional<itemdef::Definition> def;
        std::vector<size_t>            outcomes; // into `sets`
    };
    std::vector<Entry>                  entries;
    std::vector<itemdef::ModelSet>      sets; // each once, in the order they are first asked for
    std::map<itemdef::ModelSet, size_t> setAt;
    auto read = [&](std::string const& path, std::string const& text, bool vanilla) {
        std::string error;
        auto        def = itemdef::parse(path, text, error);
        if (!def) {
            if (gLog && !vanilla) gLog->warn("item definitions: {}: {}", path, error);
            return;
        }
        Entry entry{path, vanilla, {}, {}};
        for (auto const& set : itemdef::outcomes(*def)) {
            if (vanilla && !vanillaOutcomeTouched(session, set)) continue;
            auto const [it, added] = setAt.emplace(set, sets.size());
            if (added) sets.push_back(set);
            entry.outcomes.push_back(it->second);
        }
        entry.def = std::move(def);
        entries.push_back(std::move(entry));
    };
    // Which items Java holds flat (by their definition, the pack's or Java's own).
    auto const table    = java::mappings();
    auto       noteFlat = [&](std::string const& path, std::string const& text) {
        std::string error;
        auto        def = itemdef::parse(path, text, error);
        if (!def) return;
        for (auto const& set : itemdef::outcomes(*def))
            for (auto const& spec : set) {
                auto const info = session.info(itemdef::splitSpec(spec).model);
                if (!info.found || !info.flat) return;
            }
        std::string const id = canonical(def->item);
        snap.flatInJava.insert(id);
        // Its Bedrock name, where the block was renamed (Java chain -> Bedrock iron_chain).
        if (auto t = table->find(id); t != table->end() && !t->second.empty()) snap.flatInJava.insert(t->second.begin()->second.name);
    };
    for (auto const& path : files)
        if (auto text = session.read(path)) {
            read(path, *text, false);
            noteFlat(path, *text);
        }
    // Java's own definitions, for items whose textures or item models the packs replace.
    size_t vanillaCount = 0;
    try {
        for (auto const& [path, text] : session.vanillaDefinitions()) {
            ++vanillaCount;
            if (!files.contains(path)) {
                read(path, text, true);
                noteFlat(path, text);
            }
        }
    } catch (...) {
        if (gLog) gLog->warn("item definitions: reading the Java client's definitions failed");
    }

    std::vector<Drawn>     drawn(sets.size());
    std::vector<SpecIcons> icons(sessions.count());
    core::parallelFor(sets.size(), sessions.count(),
                      [&](size_t k, unsigned worker) { drawn[k] = drawOutcome(sessions.of(worker), sets[k], icons[worker]); });

    int used = 0, vanillaUsed = 0, count = 0;
    for (auto& entry : entries) {
        bool any = false;
        for (size_t const k : entry.outcomes) {
            auto& d = drawn[k];
            if (!d.ok) continue; // that outcome keeps the game's icon
            any = true;
            if (snap.defSprites.contains(sets[k])) continue;
            std::string key;
            for (auto const& m : sets[k]) key += m + "|";
            // The pictures are part of the name: for a name it knows, the game keeps the picture it built
            // held items from before a reload, which then does not fit its new place in the atlas.
            uint64_t const    hash = fnv(d.specular, fnv(d.normal, fnv(d.icon, fnv(key))));
            std::string const name = std::format("tessera_cit_d{:015x}", hash & 0xFFFFFFFFFFFFFFFull);
            std::string const path = std::string(kSpriteDir) + name;
            sprites.push_back({name, path, std::move(d.icon)});
            if (!d.normal.empty()) {
                sprites.push_back({name + "_n", path + "_n", std::move(d.normal)});
                sprites.push_back({name + "_s", path + "_s", std::move(d.specular)});
                sprites.push_back({name + ".texture_set.json", path + ".texture_set.json",
                                   std::format(R"({{"format_version":"1.16.100","minecraft:texture_set":{{"color":"{0}","normal":"{0}_normal","metalness_emissive_roughness":"{0}_mers"}}}})", name)});
            }
            snap.defSprites.emplace(sets[k], name);
            if (d.size > 0 && d.size != 16) snap.iconSize.emplace(name, d.size);
            if (d.solid) snap.solidSprites.insert(name);
            if (d.seeThrough) snap.seeThroughSprites.insert(name);
            if (d.mesh) {
                snap.handMeshes.emplace(name, std::move(d.mesh));
                snap.handIconSize.emplace(name, d.size);
            } else if (d.pose) snap.heldPoses.emplace(name, std::move(d.pose));
            ++count;
        }
        if (!entry.vanilla)
            for (auto const& w : entry.def->warnings)
                if (gLog) gLog->warn("item definitions: {}: {}", entry.path, w);
        if (!any) continue; // nothing of it can be drawn from this pack stack
        std::string const item = canonical(entry.def->item);
        snap.items.insert(item);
        snap.defs.emplace(item, std::move(*entry.def));
        ++(entry.vanilla ? vanillaUsed : used);
    }
    studiolink::count("item_defs", used);
    studiolink::count("item_icons", count);
    if (gLog && (!files.empty() || vanillaUsed))
        gLog->info("item definitions: {} of {} pack file(s) and {} of {} vanilla one(s) in use, {} icon(s)", used, files.size(),
                   vanillaUsed, vanillaCount, count);
}

std::vector<ctm::Sprite> collect(ResourcePackManager& packs) {
    auto const            start = std::chrono::steady_clock::now();
    std::set<std::string> files;
    for (auto const& path : folderpacks::current()->list("assets/minecraft/optifine/cit/"))
        if (path.ends_with(".properties")) files.insert(path);
    for (auto const& path : folderpacks::current()->list("assets/minecraft/mcpatcher/cit/"))
        if (path.ends_with(".properties")) files.insert(path);

    auto                     snap = std::make_shared<Snapshot>();
    std::vector<ctm::Sprite> sprites;
    javapacks::ItemSession   session(packs);
    Sessions                 sessions(session);
    int                      skipped = 0;
    auto const               exists = [stack = folderpacks::current()](std::string const& path) {
        auto const stamp = stack->stamp(path);
        return stamp ? *stamp != 0 : stack->read(path).has_value();
    };
    // The rules, and the icons they ask for (each once).
    struct Icon {
        std::string source, model, texture;
        std::string item; // Java's, the first one the rule is for
        std::string name; // the sprite's, once it is in `sprites`
        Drawn       drawn;
    };
    std::vector<std::pair<std::string, cit::Rule>> rules; // with their files
    std::vector<size_t>                            iconOf;
    std::vector<std::map<std::string, size_t>>     formsOf; // Java's name of the form -> icon
    std::vector<Icon>                              icons;
    std::map<std::string, size_t>                  iconAt;
    for (auto const& path : files) {
        auto text = session.read(path);
        if (!text) continue;
        std::string error;
        auto        rule = cit::parse(path, *text, error, exists);
        if (!rule) {
            ++skipped;
            if (gLog && skipped <= 10) gLog->warn("CIT: {}: {}", path, error);
            continue;
        }
        auto const icon = [&](std::string const& texture, std::string const& model, std::string const& more = {}) {
            std::string const source = (model.empty() ? "tex:" + texture : "model:" + model) + more;
            auto const [it, added]   = iconAt.emplace(source, icons.size());
            if (added) icons.push_back({source, model, texture, rule->items.empty() ? std::string() : rule->items.front(), {}, {}});
            return it->second;
        };
        std::map<std::string, size_t> forms;
        std::string                   more; // a rule's sprite stands for its forms too: it is not shared with others
        for (auto const& [name, form] : rule->forms) {
            forms.emplace(name, icon(form.first, form.second));
            more += "|" + name + "=" + form.first + form.second;
        }
        iconOf.push_back(icon(rule->texture, rule->model, more));
        formsOf.push_back(std::move(forms));
        rules.emplace_back(path, std::move(*rule));
    }
    core::parallelFor(icons.size(), sessions.count(), [&](size_t k, unsigned worker) {
        auto& icon    = icons[k];
        auto& models  = sessions.of(worker);
        auto  image   = icon.model.empty() ? models.packTexture(icon.texture) : models.icon(icon.model, {}, false);
        if (!image) return;
        icon.drawn.ok   = true;
        icon.drawn.icon = java::encodePng(*image);
        icon.drawn.size = std::max(image->width, image->height);
        if (!icon.model.empty())
            if (auto mesh = models.handMesh(icon.model, {})) icon.drawn.mesh = std::make_shared<java::HandMesh const>(std::move(*mesh));
        // A rule's texture is put on the item's own model.
        if (!icon.drawn.mesh)
            if (auto pose = models.heldPose(icon.model.empty() ? "item/" + icon.item : icon.model))
                icon.drawn.pose = std::make_shared<java::HeldPose const>(*pose);
    });
    auto const placed = [&](Icon& icon) { // among the sprites
        if (!icon.name.empty()) return;
        icon.name = std::format("tessera_cit_{:016x}", fnv(icon.drawn.icon, fnv(icon.source))); // as in collectDefinitions
        sprites.push_back({icon.name, std::string(kSpriteDir) + icon.name, std::move(icon.drawn.icon)});
        if (icon.drawn.size > 0 && icon.drawn.size != 16) snap->iconSize.emplace(icon.name, icon.drawn.size);
        if (icon.drawn.mesh) {
            snap->handMeshes.emplace(icon.name, std::move(icon.drawn.mesh));
            snap->handIconSize.emplace(icon.name, icon.drawn.size);
        } else if (icon.drawn.pose) snap->heldPoses.emplace(icon.name, std::move(icon.drawn.pose));
    };
    for (size_t k = 0; k < rules.size(); ++k) {
        auto& [path, rule] = rules[k];
        auto& icon         = icons[iconOf[k]];
        if (!icon.drawn.ok) {
            if (gLog) gLog->warn("CIT: {}: icon {} could not be drawn", path, rule.model.empty() ? rule.texture : rule.model);
            continue;
        }
        placed(icon);
        for (auto const& [name, at] : formsOf[k])
            if (auto& form = icons[at]; form.drawn.ok) {
                placed(form);
                snap->forms[icon.name].emplace(name, form.name);
            }
        for (auto const& w : rule.warnings)
            if (gLog) gLog->warn("CIT: {}: {}", path, w);
        for (auto& item : rule.items) snap->items.insert(item = canonical(item));
        snap->rules.add(std::move(rule), icon.name);
    }
    collectDefinitions(session, sessions, *snap, sprites);

    // Items whose class draws its icon with an unexported override get that override hooked.
    std::set<std::string> bedrockNames;
    for (auto const& item : snap->items)
        for (auto const& b : itemids::fromJava(item)) bedrockNames.insert(b.id);
    for (auto const& name : bedrockNames) {
        try {
            ItemStack probe;
            probe.reinit("minecraft:" + name, 1, 0);
            if (Item const* item = probe.isNull() ? nullptr : probe.mItem.get()) {
                coverItem(*item, name);
                coverColor(*item);
            }
        } catch (...) {}
    }
    snap->rules.sortByWeight();
    studiolink::count("cit_rules", snap->rules.size());
    studiolink::count("cit_icons", sprites.size());
    if (gLog && (!files.empty()))
        gLog->info("CIT: {} rule(s) for {} item(s), {} icon(s) from {} file(s), {} skipped; {} ms", snap->rules.size(),
                   snap->items.size(), sprites.size(), files.size(), skipped,
                   std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    std::set<uint32_t> rampSizes{16}; // the white sprites held 3D models point at (kAlphaSprite)
    for (auto const& [sprite, size] : snap->handIconSize)
        if (size >= 16 && size <= 1024) rampSizes.insert(size);
    if (!snap->handMeshes.empty())
        for (uint32_t const n : rampSizes) {
            java::Image ramp;
            ramp.width = ramp.height = n;
            ramp.pixels.assign(size_t(n) * n, 0u);
            for (uint32_t a = 0; a < 256; ++a) ramp.pixels[(a / 16) * n + a % 16] = (a << 24) | 0xFFFFFFu;
            std::string const name = std::format("{}_{}", kAlphaSprite, n);
            sprites.push_back({name, std::string(kSpriteDir) + name, java::encodePng(ramp)});
        }
    gRampSprite.store(!snap->handMeshes.empty());
    gSnap.publish(snap->rules.empty() && snap->defs.empty() ? nullptr : std::move(snap));
    picturesChanged(); // gHandScale knows the meshes of this snapshot only once they are built
    return sprites;
}

bool install(ll::io::Logger& logger, std::filesystem::path const& dataDir) {
    if (gInstalled) return true;
    gLog         = &logger;
    gDiagPath    = dataDir / "cit_diag.log";
    gDiagBudget.store(debugLogging() ? 600 : 0);
    std::error_code ec;
    std::filesystem::create_directories(dataDir, ec);
    int failures = 0;
    std::string off; // test switch: data/cit_off.txt lists hooks to leave out
    {
        std::ifstream in(dataDir / "cit_off.txt");
        std::getline(in, off);
    }
    auto on = [&](char const* n) {
        bool const skip = off.find(n) != std::string::npos;
        if (skip) logger.warn("CIT: hook {} left out (cit_off.txt)", n);
        return !skip;
    };
    if (on("icon")) failures += ItemIconHook::hook() != 0;
    if (on("blockicon")) failures += BlockItemIconHook::hook() != 0;
    if (on("guinew")) failures += GuiItemNewHook::hook() != 0;
    if (on("armoricon")) failures += ArmorIconHook::hook() != 0;
    if (on("update")) failures += InvUpdateHook::hook() != 0;
    if (on("container")) failures += ContainerStackHook::hook() != 0;
    if (on("rendertype")) failures += RenderTypeHook::hook() != 0;
    if (on("iconblit")) failures += IconBlitHook::hook() != 0;
    if (on("handcolor")) failures += HandItemHook::hook() != 0;
    if (on("slotblock")) {
        failures += SlotItemHook::hook() != 0;
        failures += GraphicsForBlockHook::hook() != 0;
    }
    if (on("heldkey")) {
        void* const key = ll::memory::SignatureView(ll::memory::Signature::parse(kHeldKeySig)).resolve(true);
        if (!key) logger.warn("CIT: held-item key not found; items of one kind share the look of the first one held");
        else if (ll::memory::hook(key, reinterpret_cast<void*>(&heldKeyDetour), reinterpret_cast<void**>(&gHeldKeyOrigin), ll::memory::HookPriority::Normal) != 0)
            ++failures;
        else gHeldKeyTarget = key;
    }
    if (on("handmodel")) {
        failures += FirstPersonHook::hook() != 0;
        failures += RenderObjectHook::hook() != 0;
        failures += DroppedHook::hook() != 0;
        failures += FrameCallHook::hook() != 0;
        failures += ItemPoseHook::hook() != 0;
        void* const item = ll::memory::SignatureView(ll::memory::Signature::parse(kTexItemSig)).resolve(true);
        void* const tess = ll::memory::SignatureView(ll::memory::Signature::parse(kTexTessSig)).resolve(true);
        if (!item || !tess) logger.warn("CIT: held-item mesh functions not found; 3D item models are held flat");
        else if (ll::memory::hook(item, reinterpret_cast<void*>(&texItemDetour), reinterpret_cast<void**>(&gTexItemOrigin), ll::memory::HookPriority::Normal) != 0)
            ++failures;
        else if (gTexItemTarget = item; ll::memory::hook(tess, reinterpret_cast<void*>(&texTessDetour), reinterpret_cast<void**>(&gTexTessOrigin), ll::memory::HookPriority::Normal) != 0)
            ++failures;
        else gTexTessTarget = tess;
    }

    gInstalled = true;
    if (!failures) return true;
    logger.error("CIT: {} hook(s) failed to install", failures);
    uninstall(); // those that are in: none may stay behind in a mod that does not load
    return false;
}

void uninstall() {
    if (!gInstalled) return;
    uncoverAll();
    HandItemHook::unhook();
    ItemPoseHook::unhook();
    FirstPersonHook::unhook();
    RenderObjectHook::unhook();
    DroppedHook::unhook();
    FrameCallHook::unhook();
    if (gTexTessTarget) ll::memory::unhook(gTexTessTarget, reinterpret_cast<void*>(&texTessDetour));
    if (gTexItemTarget) ll::memory::unhook(gTexItemTarget, reinterpret_cast<void*>(&texItemDetour));
    if (gHeldKeyTarget) ll::memory::unhook(gHeldKeyTarget, reinterpret_cast<void*>(&heldKeyDetour));
    gTexItemTarget = gTexTessTarget = gHeldKeyTarget = nullptr;
    uncoverColors();
    IconBlitHook::unhook();
    GraphicsForBlockHook::unhook();
    SlotItemHook::unhook();
    RenderTypeHook::unhook();
    ContainerStackHook::unhook();
    InvUpdateHook::unhook();
    ArmorIconHook::unhook();
    BlockItemIconHook::unhook();
    GuiItemNewHook::unhook();
    ItemIconHook::unhook();
    gInstalled = false;
}

} // namespace tessera::game::items
