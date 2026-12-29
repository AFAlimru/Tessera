#include "game/WorldStates.h"
#include "game/Engine.h"

#include "ll/api/io/Logger.h"
#include "ll/api/service/TargetedBedrock.h"

#include "mc/client/game/ClientInstance.h"
#include "mc/client/renderer/chunks/RenderChunkCoordinator.h"
#include "mc/deps/shared_types/v1_26_20/block/NoteBlockInstrument.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/actor/BlockActor.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/actor/BlockActorType.h"
#include "mc/world/level/block/actor/ComparatorBlockActor.h"
#include "mc/world/level/block/actor/JukeboxBlockActor.h"
#include "mc/world/level/block/actor/NoteBlockActor.h"

#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace tessera::game::world {
namespace {

ll::io::Logger*  gLog = nullptr;
std::atomic<int> gReadLogBudget{24};

struct PosKey {
    int  dim, x, y, z;
    bool operator==(PosKey const&) const = default;
};
struct PosKeyHash {
    size_t operator()(PosKey const& k) const noexcept {
        uint64_t h = uint64_t(uint32_t(k.x)) * 0x9E3779B97F4A7C15ull;
        h ^= uint64_t(uint32_t(k.z)) * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
        h ^= uint64_t(uint32_t(k.y) | (uint64_t(uint32_t(k.dim)) << 32)) * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
        return size_t(h);
    }
};

struct Slot {
    StateMap builtin; // what rules see: block entity reads, corrected by block events
    StateMap polled;  // the block entity as last read (it can lag behind the server)
    StateMap pushed;  // set by other mods through the API
};

std::shared_mutex                              gSnapMutex;
std::unordered_map<PosKey, Slot, PosKeyHash>   gSnap;
std::mutex                                     gQueueMutex;
std::unordered_set<PosKey, PosKeyHash>         gWanted; // seen by a build thread, not read yet
std::vector<PosKey>                            gDirty;  // pushed values changed
// Client thread only.
std::vector<PosKey>                            gTracked;
std::unordered_set<PosKey, PosKeyHash>         gTrackedSet;
size_t                                         gPollCursor = 0;

constexpr std::string_view kNote      = "minecraft:noteblock";
constexpr std::string_view kJukebox   = "minecraft:jukebox";
constexpr std::string_view kCompOn    = "minecraft:powered_comparator";
constexpr std::string_view kCompOff   = "minecraft:unpowered_comparator";
constexpr size_t           kPollPerTick = 256;

// Java's names, so packs can be written the Java way; Bedrock-only ones keep Bedrock's.
constexpr char const* kInstruments[] = {
    "harp", "basedrum", "snare", "hat", "bass", "flute", "bell", "guitar", "chime", "xylophone",
    "iron_xylophone", "cow_bell", "didgeridoo", "bit", "banjo", "pling", "trumpet", "trumpet_exposed",
    "trumpet_weathered", "trumpet_oxidized", "zombie", "skeleton", "creeper", "dragon", "wither_skeleton",
    "piglin", "none"};

StateValue intValue(int64_t v) {
    StateValue s;
    s.kind = StateValue::Kind::Int;
    s.i    = v;
    return s;
}
StateValue boolValue(bool v) {
    StateValue s;
    s.kind = StateValue::Kind::Bool;
    s.i    = v;
    return s;
}
StateValue stringValue(std::string v) {
    StateValue s;
    s.kind = StateValue::Kind::String;
    s.s    = std::move(v);
    return s;
}

bool sameValue(StateValue const& a, StateValue const& b) {
    return a.kind == b.kind && a.i == b.i && a.s == b.s;
}
bool sameMap(StateMap const& a, StateMap const& b) {
    if (a.size() != b.size()) return false;
    for (auto ia = a.begin(), ib = b.begin(); ia != a.end(); ++ia, ++ib)
        if (ia->first != ib->first || !sameValue(ia->second, ib->second)) return false;
    return true;
}

bool isLeaves(std::string_view block) { return block.find("leaves") != std::string_view::npos; }

// Java's "logs" tag: what keeps leaves alive.
bool isLog(std::string_view block) {
    return block.ends_with("_log") || block.ends_with("_wood") || block.ends_with("_stem") || block.ends_with("_hyphae");
}

StateMap defaults(std::string_view block) {
    StateMap m;
    if (block == kNote) {
        m.emplace("tessera:note", intValue(0));
        m.emplace("tessera:instrument", stringValue("harp"));
    } else if (block == kJukebox) {
        m.emplace("tessera:has_record", boolValue(false));
    } else if (block == kCompOn || block == kCompOff) {
        m.emplace("tessera:output", intValue(0));
    }
    return m;
}

void hashInto(uint64_t& h, StateMap const& m) {
    for (auto const& [k, v] : m) {
        auto text = k + '=' + v.toString() + ';';
        for (unsigned char c : text) h = (h ^ c) * 0x100000001B3ull; // FNV-1a
    }
}

// Leaves: steps to the nearest log through leaves, as Java's distance, but by Bedrock's
    // rule: a log within 4 steps keeps leaves alive (Java: 6). 7 = too far, the leaves decay.
constexpr int kLeafReach = 4;
constexpr int kLeafSpan  = 2 * kLeafReach + 1;
// `open`: no log was found, but a chunk the way leads into is not loaded.
int leavesDistance(BlockSource& region, BlockPos const& start, bool& open) {
    struct Step { int8_t x, y, z, n; };
    Step                                               queue[kLeafSpan * kLeafSpan * kLeafSpan];
    std::bitset<kLeafSpan * kLeafSpan * kLeafSpan>     seen;
    size_t                                             head = 0, tail = 0;
    auto visit = [&](int x, int y, int z) {
        size_t const at = size_t(((x + kLeafReach) * kLeafSpan + y + kLeafReach) * kLeafSpan + z + kLeafReach);
        if (seen[at]) return false;
        return seen[at] = true, true;
    };
    visit(0, 0, 0);
    queue[tail++] = {0, 0, 0, 0};
    static constexpr int d[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    while (head < tail) {
        Step const s = queue[head++];
        if (s.n >= kLeafReach) continue;
        for (auto const& o : d) {
            int const x = s.x + o[0], y = s.y + o[1], z = s.z + o[2];
            if (!visit(x, y, z)) continue;
            BlockPos const n{start.x + x, start.y + y, start.z + z};
            if (((n.x >> 4) != (start.x >> 4) || (n.z >> 4) != (start.z >> 4)) && !region.getChunkAt(n)) {
                open = true;
                continue;
            }
            std::string const& name = region.getBlock(n).getTypeName();
            if (isLog(name)) return s.n + 1;
            if (isLeaves(name)) queue[tail++] = {int8_t(x), int8_t(y), int8_t(z), int8_t(s.n + 1)};
        }
    }
    return 7;
}

// Leaves are many (a forest in view has hundreds of thousands), so theirs are kept as one byte per
// block and worked out once: when first drawn, and again when a log or leaves near them change.
using LeafSection = std::array<uint8_t, 4096>; // 0: not known yet
std::shared_mutex                                                       gLeafMutex;
std::unordered_map<PosKey, std::unique_ptr<LeafSection>, PosKeyHash>    gLeafSections; // by section (16 blocks)
std::mutex                                                              gLeafQueueMutex;
std::unordered_set<PosKey, PosKeyHash>                                  gLeafWanted;   // drawn, not known yet
std::vector<PosKey>                                                     gLeafChanges;  // a log or leaves came or went here
// Client thread only.
std::unordered_set<PosKey, PosKeyHash>                                  gLeafOpen;     // waiting for a chunk beside them
size_t                                                                  gLeafSweep = 0;

PosKey sectionOf(PosKey const& k) { return {k.dim, k.x >> 4, k.y >> 4, k.z >> 4}; }
size_t inSection(PosKey const& k) { return size_t(((k.x & 15) << 8) | ((k.y & 15) << 4) | (k.z & 15)); }
int    leafAt(PosKey const& k) { // with gLeafMutex held
    auto const it = gLeafSections.find(sectionOf(k));
    return it == gLeafSections.end() ? 0 : (*it->second)[inSection(k)];
}

// The number a distance looks like for this block's rules (see RuleSet::lookHash).
uint64_t leafLook(RuleSet const& rules, uint64_t generation, std::string const& block, int distance) {
    static uint64_t                                             made = 0;
    static std::unordered_map<std::string, std::array<uint64_t, 8>> looks;
    if (made != generation) looks.clear(), made = generation;
    auto [it, fresh] = looks.try_emplace(block);
    if (fresh)
        for (int d : {1, 2, 3, 4, 7}) it->second[size_t(d)] = rules.lookHash(block, "tessera:distance", d);
    return it->second[size_t(distance)];
}

void leafTick(BlockSource& region, int dim, RuleSet const& rules, uint64_t generation, std::vector<PosKey>& dirty) {
    auto const until = std::chrono::steady_clock::now() + std::chrono::microseconds(1000);
    auto const late  = [&] { return std::chrono::steady_clock::now() > until; };
    auto const work  = [&](PosKey const& k) {
        BlockPos const pos{k.x, k.y, k.z};
        std::string const& name = region.getBlock(pos).getTypeName();
        if (!isLeaves(name)) return;
        bool      open = false;
        int const now  = leavesDistance(region, pos, open);
        if (open && now == 7) { // not to be told yet: as it is until the chunk is there
            if (region.getChunkAt(pos)) gLeafOpen.insert(k);
            return;
        }
        int before;
        {
            std::unique_lock lock(gLeafMutex);
            auto& section = gLeafSections[sectionOf(k)];
            if (!section) section = std::make_unique<LeafSection>();
            auto& slot = (*section)[inSection(k)];
            before     = slot ? slot : 1;
            slot       = uint8_t(now);
        }
        if (before != now && leafLook(rules, generation, name, before) != leafLook(rules, generation, name, now)) dirty.push_back(k);
    };

    std::vector<PosKey> changes, wanted;
    {
        std::lock_guard lock(gLeafQueueMutex);
        size_t const n = std::min<size_t>(gLeafChanges.size(), 64);
        changes.assign(gLeafChanges.begin(), gLeafChanges.begin() + std::ptrdiff_t(n));
        gLeafChanges.erase(gLeafChanges.begin(), gLeafChanges.begin() + std::ptrdiff_t(n));
        for (auto it = gLeafWanted.begin(); it != gLeafWanted.end() && wanted.size() < 1024;) {
            if (it->dim == dim) {
                wanted.push_back(*it);
                it = gLeafWanted.erase(it);
            } else ++it;
        }
    }
    std::unordered_set<PosKey, PosKeyHash> near; // known leaves a change can reach
    for (auto const& c : changes) {
        if (c.dim != dim) continue;
        std::shared_lock lock(gLeafMutex);
        for (int x = -kLeafReach; x <= kLeafReach; ++x)
            for (int y = -kLeafReach; y <= kLeafReach; ++y)
                for (int z = -kLeafReach; z <= kLeafReach; ++z)
                    if (std::abs(x) + std::abs(y) + std::abs(z) <= kLeafReach)
                        if (PosKey const k{dim, c.x + x, c.y + y, c.z + z}; leafAt(k)) near.insert(k);
    }
    for (auto const& k : near) work(k);
    size_t done = 0;
    while (done < wanted.size() && !late()) work(wanted[done++]);
    if (done < wanted.size()) {
        std::lock_guard lock(gLeafQueueMutex);
        gLeafWanted.insert(wanted.begin() + std::ptrdiff_t(done), wanted.end());
    }
    static std::vector<PosKey> again; // a round of the waiting ones, a few per tick
    if (again.empty()) {
        again.assign(gLeafOpen.begin(), gLeafOpen.end());
        gLeafOpen.clear();
    }
    for (int n = 0; n < 32 && !again.empty() && !late(); ++n) {
        PosKey const k = again.back();
        again.pop_back();
        if (k.dim == dim) work(k);
    }
    // Chunks that went away take their distances with them (they may come back changed).
    static std::vector<PosKey> sections;
    if (gLeafSweep >= sections.size()) {
        std::shared_lock lock(gLeafMutex);
        sections.clear();
        for (auto const& [k, s] : gLeafSections) sections.push_back(k);
        gLeafSweep = 0;
    }
    for (int n = 0; n < 32 && gLeafSweep < sections.size(); ++n) {
        PosKey const k = sections[gLeafSweep++];
        if (k.dim == dim && region.getChunkAt(BlockPos{k.x * 16, k.y * 16, k.z * 16})) continue;
        std::unique_lock lock(gLeafMutex);
        gLeafSections.erase(k);
    }
}

// Client thread: the values a block entity holds now, or none when it is gone.

std::optional<StateMap> readEntity(BlockSource& region, BlockPos const& pos) {
    BlockActor* actor = region.getBlockEntity(pos);
    if (!actor) return std::nullopt;
    StateMap m;
    switch (actor->getType()) {
    case BlockActorType::Music: {
        auto& note = static_cast<NoteBlockActor&>(*actor);
        m.emplace("tessera:note", intValue(int(note.mNote)));
        auto instrument = NoteBlockActor::getInstrument(region, pos);
        auto index      = instrument ? size_t(*instrument) : std::size(kInstruments) - 1;
        m.emplace("tessera:instrument", stringValue(index < std::size(kInstruments) ? kInstruments[index] : "none"));
        break;
    }
    case BlockActorType::Jukebox:
        m.emplace("tessera:has_record", boolValue(!static_cast<JukeboxBlockActor&>(*actor).mRecord.get().isNull()));
        break;
    case BlockActorType::Comparator:
        m.emplace("tessera:output", intValue(static_cast<ComparatorBlockActor&>(*actor).mOutput));
        break;
    default: return std::nullopt;
    }
    return m;
}

// Rebuild the block's chunk right away, like a block the player just changed.
// (onAreaChanged queues a low-priority rebuild that shows up 1-2 s later.)
void markDirty(RenderChunkCoordinator& coordinator, PosKey const& k) {
    BlockPos pos{k.x, k.y, k.z};
    coordinator._setDirty(pos, pos, /*immediate*/ true, /*changesVisibility*/ false, /*canInterlock*/ false);
}

} // namespace

void setLogger(ll::io::Logger* logger) { gLog = logger; }

bool hasBuiltinEntityStates(std::string_view block) {
    return block == kNote || block == kJukebox || block == kCompOn || block == kCompOff;
}

uint64_t collect(int dimension, int x, int y, int z, std::string_view blockName, StateMap& out) {
    PosKey   key{dimension, x, y, z};
    uint64_t h       = 0xCBF29CE484222325ull;
    bool     builtin = hasBuiltinEntityStates(blockName);
    {
        std::shared_lock lock(gSnapMutex);
        if (auto it = gSnap.find(key); it != gSnap.end()) {
            if (builtin && it->second.builtin.empty()) {
                auto d = defaults(blockName);
                hashInto(h, d);
                for (auto& [k, v] : d) out.insert_or_assign(k, v);
            }
            hashInto(h, it->second.builtin);
            hashInto(h, it->second.pushed);
            for (auto const& [k, v] : it->second.builtin) out.insert_or_assign(k, v);
            for (auto const& [k, v] : it->second.pushed) out.insert_or_assign(k, v);
            if (!builtin || !it->second.builtin.empty()) return h;
        } else if (builtin) {
            auto d = defaults(blockName);
            hashInto(h, d);
            for (auto& [k, v] : d) out.insert_or_assign(k, v);
        }
    }
    if (builtin) {
        std::lock_guard lock(gQueueMutex);
        gWanted.insert(key);
    }
    return h;
}

int leafDistance(int dimension, int x, int y, int z, StateMap& out) {
    PosKey const key{dimension, x, y, z};
    int          distance;
    {
        std::shared_lock lock(gLeafMutex);
        distance = leafAt(key);
    }
    if (!distance) {
        std::lock_guard lock(gLeafQueueMutex);
        gLeafWanted.insert(key);
        distance = 1;
    }
    out.insert_or_assign("tessera:distance", intValue(distance));
    return distance;
}

void blockChanged(int dimension, int x, int y, int z, std::string_view before, std::string_view after) {
    auto const kind = [](std::string_view b) { return isLog(b) ? 2 : isLeaves(b) ? 1 : 0; };
    if (kind(before) == kind(after)) return;
    {
        std::shared_lock lock(gLeafMutex);
        if (gLeafSections.empty()) return;
    }
    std::lock_guard lock(gLeafQueueMutex);
    gLeafChanges.push_back({dimension, x, y, z});
}

void tick(RenderChunkCoordinator& coordinator, std::shared_ptr<RuleSet const> const& rules, uint64_t generation) {
    auto client = ll::service::getClientInstance();
    if (!client) return;
    BlockSource* region = client->getRegion();
    if (!region) return;
    // A different world: values (polled or pushed by other mods) belong to the old one.
    static void const* lastLevel = nullptr;
    if (void const* level = client->getLevel(); level != lastLevel) {
        if (lastLevel) reset();
        lastLevel = level;
    }
    int const dim = int(region->getDimensionId());
    if (dim != int(coordinator.mDimensionId.get())) return;

    std::vector<PosKey> dirty;
    {
        std::lock_guard lock(gQueueMutex);
        for (auto it = gWanted.begin(); it != gWanted.end();) {
            if (it->dim == dim) {
                if (gTrackedSet.insert(*it).second) gTracked.push_back(*it);
                it = gWanted.erase(it);
            } else ++it;
        }
        for (auto it = gDirty.begin(); it != gDirty.end();) {
            if (it->dim == dim) {
                dirty.push_back(*it);
                it = gDirty.erase(it);
            } else ++it;
        }
    }

    // Poll tracked block entities round-robin; values change without a block change.
    size_t const n = std::min(gTracked.size(), kPollPerTick);
    for (size_t i = 0; i < n && !gTracked.empty(); ++i) {
        if (gPollCursor >= gTracked.size()) gPollCursor = 0;
        PosKey const k = gTracked[gPollCursor];
        if (k.dim != dim) {
            ++gPollCursor;
            continue;
        }
        auto values = readEntity(*region, BlockPos{k.x, k.y, k.z});
        if (!values) { // block entity gone (block broken or chunk unloaded): forget it
            gTrackedSet.erase(k);
            gTracked[gPollCursor] = gTracked.back();
            gTracked.pop_back();
            std::unique_lock lock(gSnapMutex);
            if (auto it = gSnap.find(k); it != gSnap.end()) {
                it->second.builtin.clear();
                if (it->second.pushed.empty()) gSnap.erase(it);
            }
            continue;
        }
        bool changed = false;
        {
            std::unique_lock lock(gSnapMutex);
            auto& slot = gSnap[k];
            // The client's block entity is not resent when a note block is tuned, so a
            // read only counts when the entity itself changed (load, chunk resend);
            // block events keep `builtin` current in between.
            if (!slot.polled.empty() && sameMap(slot.polled, *values)) {
                ++gPollCursor;
                continue;
            }
            slot.polled = *values;
            if (slot.builtin.empty()) {
                // First read: build threads used defaults; rebuild only if those were wrong.
                StateMap d;
                for (auto const& [key, v] : *values)
                    if (key == "tessera:note" || key == "tessera:instrument") d = defaults(kNote);
                    else if (key == "tessera:has_record") d = defaults(kJukebox);
                    else if (key == "tessera:output") d = defaults(kCompOn);
                changed = !sameMap(d, *values);
                slot.builtin = std::move(*values);
            } else if (!sameMap(slot.builtin, *values)) {
                slot.builtin = std::move(*values);
                changed      = true;
            }
            if (changed && gLog && gReadLogBudget.fetch_sub(1) > 0) {
                std::string text;
                for (auto const& [key, v] : slot.builtin) text += key + '=' + v.toString() + ' ';
                if (debugLogging()) gLog->info("block entity @({},{},{}) dim {}: {}", k.x, k.y, k.z, k.dim, text);
            }
        }
        ++gPollCursor;
        if (changed) dirty.push_back(k);
    }
    if (rules) leafTick(*region, dim, *rules, generation, dirty);
    for (auto const& k : dirty) markDirty(coordinator, k);
    { // Diagnostics: block-level rebuilds per 5 s (should be rare when nothing changes).
        static size_t marked = 0;
        static auto   last   = std::chrono::steady_clock::now();
        marked += dirty.size();
        if (auto now = std::chrono::steady_clock::now(); now - last > std::chrono::seconds(5)) {
            if (gLog && marked && debugLogging()) gLog->info("world states: {} position rebuild(s) in the last 5 s, {} tracked", marked, gTracked.size());
            marked = 0;
            last   = now;
        }
    }
}

void noteEvent(int dimension, int x, int y, int z, int instrument, int note) {
    PosKey k{dimension, x, y, z};
    StateMap values;
    values.emplace("tessera:note", intValue(note));
    values.emplace("tessera:instrument",
                   stringValue(instrument >= 0 && size_t(instrument) < std::size(kInstruments) ? kInstruments[instrument] : "none"));
    {
        std::unique_lock lock(gSnapMutex);
        auto& slot = gSnap[k];
        if (sameMap(slot.builtin, values)) return;
        slot.builtin = std::move(values);
        if (gLog && gReadLogBudget.fetch_sub(1) > 0)
            if (debugLogging()) gLog->info("note block event @({},{},{}) dim {}: note={} instrument={}", x, y, z, dimension, note, instrument);
    }
    std::lock_guard lock(gQueueMutex);
    gDirty.push_back(k);
}

bool push(int dimension, int x, int y, int z, std::string_view key, StateValue value) {
    if (key.find(':') == std::string_view::npos || key.starts_with("tessera:") || key.starts_with("minecraft:")) return false;
    PosKey k{dimension, x, y, z};
    {
        std::unique_lock lock(gSnapMutex);
        auto& pushed = gSnap[k].pushed;
        auto  it     = pushed.find(key);
        if (it != pushed.end() && sameValue(it->second, value)) return true;
        pushed.insert_or_assign(std::string(key), std::move(value));
    }
    std::lock_guard lock(gQueueMutex);
    gDirty.push_back(k);
    return true;
}

void requestRebuild(int dimension, int x, int y, int z) {
    std::lock_guard lock(gQueueMutex);
    gDirty.push_back(PosKey{dimension, x, y, z});
}

bool clear(int dimension, int x, int y, int z, std::string_view key) {
    PosKey k{dimension, x, y, z};
    {
        std::unique_lock lock(gSnapMutex);
        auto it = gSnap.find(k);
        if (it == gSnap.end()) return false;
        auto p = it->second.pushed.find(key);
        if (p == it->second.pushed.end()) return false;
        it->second.pushed.erase(p);
        if (it->second.pushed.empty() && it->second.builtin.empty()) gSnap.erase(it);
    }
    std::lock_guard lock(gQueueMutex);
    gDirty.push_back(k);
    return true;
}

void reset() {
    std::unique_lock lock(gSnapMutex);
    std::lock_guard  qlock(gQueueMutex);
    gSnap.clear();
    gWanted.clear();
    gDirty.clear();
    gTracked.clear();
    gTrackedSet.clear();
    gPollCursor = 0;
    std::unique_lock leaves(gLeafMutex);
    std::lock_guard  leafQueue(gLeafQueueMutex);
    gLeafSections.clear();
    gLeafWanted.clear();
    gLeafChanges.clear();
    gLeafOpen.clear();
}

} // namespace tessera::game::world
