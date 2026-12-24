// Tessera - what Tessera Studio reads back from the game. See StudioLink.h.
#include "game/StudioLink.h"

#include <ll/api/io/Logger.h>
#include <ll/api/io/Sink.h>
#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

namespace tessera::game::studiolink {

namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kMaxProblems = 500;

struct Problem {
    bool        error = false;
    std::string text;
    bool        operator==(Problem const&) const = default;
};

// What the report says about one load.
struct Load {
    std::string                   reason;
    int64_t                       started = 0; // unix ms
    int64_t                       ms      = 0;
    std::map<std::string, size_t> counts;
    std::vector<Problem>          problems;
    size_t                        dropped = 0;
};

std::mutex                         gMutex;
std::filesystem::path              gDir;
std::map<std::string, std::string> gPending; // files still to write: name, text
Load                               gLoad;
std::optional<Load>                gBefore;  // the load before, until this one has read anything
std::vector<Problem>               gWaiting; // logged by a pack change nothing was read for yet
Clock::time_point                  gStartedAt{};
Clock::time_point                  gLoadedAt{};
Clock::time_point                  gLastLine{};
bool                               gOpen    = false; // there is something to report
bool                               gLoading = false; // ... and the packs are being loaded
bool                               gOwn     = false; // Tessera's own reload: it always says when it ends
bool                               gWorked  = false; // an atlas was built for this load
bool                               gLoaded  = false; // the rules are in; waiting for quiet
bool                               gStray   = false; // only a problem logged after the load
bool                               gStale   = false; // the packs changed and were not read since
int64_t                            gReportAt = 0;    // unix ms of the last report written
bool                               gInWorld  = false;
bool                               gStatusDirty = true;

int64_t unixMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// Whole or not at all: Studio may read at any moment. False when the file could not be replaced
// (Studio, or a virus scanner, has it open just now).
bool writeFile(std::string const& name, std::string const& text) {
    std::filesystem::path const file = gDir / name, tmp = gDir / (name + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << text;
        out.close();
        if (!out) return false;
    }
    return MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// What cannot be written now is tried again at the next tick.
void flushLocked() {
    std::erase_if(gPending, [](auto const& f) { return writeFile(f.first, f.second); });
}

void putLocked(char const* name, nlohmann::json const& j, int indent = -1) {
    if (gDir.empty()) return;
    // Messages hold file names and the system's error texts, which need not be UTF-8.
    gPending[name] = j.dump(indent, ' ', false, nlohmann::json::error_handler_t::replace);
}

void putStatusLocked() {
    putLocked("studio_status.json", {
        {"link",     kLinkVersion           },
        {"pid",      GetCurrentProcessId()  },
        {"in_world", gInWorld               },
        {"loading",  gLoading               },
        {"report",   gReportAt              },
        {"written",  unixMs()               },
    });
    gStatusDirty = false;
}

void putReportLocked() {
    nlohmann::json problems = nlohmann::json::array();
    for (auto const& p : gLoad.problems) problems.push_back({{"level", p.error ? "error" : "warn"}, {"text", p.text}});
    gReportAt = unixMs();
    putLocked("studio_report.json", {
        {"link",     kLinkVersion       },
        {"reason",   gLoad.reason       },
        {"started",  gLoad.started      },
        {"finished", gReportAt          },
        {"ms",       gLoad.ms           },
        {"counts",   gLoad.counts       },
        {"problems", std::move(problems)},
        {"dropped",  gLoad.dropped      },
    }, 1);
}

void startClockLocked() {
    gLoad.started = unixMs();
    gStartedAt    = Clock::now();
}

void beginLocked(char const* reason) {
    gLoad        = {};
    gLoad.reason = reason;
    startClockLocked();
    gLastLine = gStartedAt;
    gBefore.reset();
    gWaiting.clear();
    gOpen = gLoading = gStatusDirty = true;
    gOwn = gWorked = gLoaded = gStray = gStale = false;
}

void addProblemLocked(Problem p) {
    auto& all = gLoad.problems;
    if (std::find(all.begin(), all.end(), p) != all.end()) return; // said before (the same packs read again)
    if (!gOpen) gOpen = gLoaded = gStray = true; // a problem outside a load (e.g. a pack read later) still shows
    if (all.size() >= kMaxProblems) ++gLoad.dropped;
    else all.push_back(std::move(p));
}

// The load is over: its report goes out.
void finishLocked() {
    if (!gStray) gLoad.ms = std::chrono::duration_cast<std::chrono::milliseconds>((gLoaded ? gLoadedAt : gLastLine) - gStartedAt).count();
    // Rules that come after a report given up waiting for them still belong to that load.
    gWorked = gWorked && !gLoaded;
    gOpen = gLoading = gOwn = gLoaded = gStray = false;
    gBefore.reset();
    putReportLocked();
    gStatusDirty = true;
}

// Nothing is read for now (the game's menu): not a load. The one before stays the last one; what
// the pack change logged is shown with it, and again with the load that reads the packs.
void idleLocked() {
    gLoading     = false;
    gStatusDirty = true;
    if (!gBefore) return; // the game's start: its report waits for the first world
    gWaiting = std::move(gLoad.problems);
    gLoad    = std::move(*gBefore);
    gBefore.reset();
    gOpen  = false;
    gStale = true;
    for (auto const& p : gWaiting) addProblemLocked(p);
}

// Every line Tessera logs passes here; warnings and errors go into the report.
class ReportSink : public ll::io::SinkBase {
public:
    void append(ll::io::LogMessageView const& view) override {
        std::lock_guard lock(gMutex);
        gLastLine = Clock::now();
        if (view.lvl > ll::io::LogLevel::Warn || view.lvl == ll::io::LogLevel::Off) return;
        addProblemLocked({view.lvl <= ll::io::LogLevel::Error, std::string(view.msg)});
    }
    void setFormatter(ll::Polymorphic<ll::io::Formatter>) override {}
};

} // namespace

void init(ll::io::Logger& logger, std::filesystem::path const& dataDir) {
    {
        std::lock_guard lock(gMutex);
        gDir = dataDir;
        beginLocked("start");
        putStatusLocked();
        flushLocked();
    }
    logger.setSink("tessera-studio", std::make_shared<ReportSink>());
}

void beginLoad(char const* reason, bool unlessLoading) {
    std::lock_guard lock(gMutex);
    if (std::string_view(reason) == "quick") { // only the Java bake is worked out again
        Load keep = std::move(gLoad);
        bool const stale = gStale;
        beginLocked(reason);
        gOwn           = true;
        gStale         = stale;
        gLoad.counts   = std::move(keep.counts);
        gLoad.problems = std::move(keep.problems);
        gLoad.dropped  = keep.dropped;
        for (char const* k : {"java_rules", "java_images", "java_problems"}) gLoad.counts.erase(k);
        std::erase_if(gLoad.problems, [](Problem const& p) { return p.text.starts_with("Java packs:"); });
        return;
    }
    if (!unlessLoading) {
        beginLocked(reason);
        gOwn = true;
        return;
    }
    if (gOpen && !gStray) { // the load under way, or the game's start still waiting for a world
        gLastLine = Clock::now();
        return;
    }
    Load before = std::move(gLoad);
    beginLocked(reason);
    gBefore = std::move(before);
}

void count(char const* key, size_t n) {
    std::lock_guard lock(gMutex);
    gLoad.counts[key] = n;
    gLastLine         = Clock::now();
}

void work() {
    std::lock_guard lock(gMutex);
    if (gStale) {
        auto waiting = std::move(gWaiting);
        beginLocked("packs");
        gLoad.problems = std::move(waiting);
    }
    if (!gLoading) gLoading = gStatusDirty = true;
    // From here on, not from the pack change or the game's start: the player may have been in the menu.
    if ((!gWorked || !gOpen) && !gOwn) startClockLocked();
    if (!gOpen || gStray) { // the same packs read again (another world): what was logged stays true
        gLoad.reason  = "game";
        gLoad.dropped = 0; // what does not fit is counted again
    }
    gOpen = gWorked = true;
    gLoaded = gStray = false;
    gBefore.reset();
    gLastLine = Clock::now();
}

void loaded() {
    std::lock_guard lock(gMutex);
    if ((!gOpen || gStray) && !gWorked) { // block textures read again, with the atlas as it was
        gLoad.reason = "game";
        startClockLocked();
    }
    gLastLine = gLoadedAt = Clock::now();
    gOpen = gLoaded = true;
    gStray          = false;
}

void tick(bool inWorld) {
    static int frame = 0;
    if (++frame % 15) return; // four times a second is plenty
    std::lock_guard lock(gMutex);
    try {
        if (inWorld != gInWorld) gInWorld = inWorld, gStatusDirty = true;
        // Once the rules are in and nothing was logged for 2 s, the load is over. Tessera's own
        // reloads always say when they end; the game's may end without rules (no world opened).
        auto const quiet = Clock::now() - gLastLine;
        if (gOpen && gLoaded) {
            if (quiet > std::chrono::seconds(2)) finishLocked();
        } else if (gLoading && !gOwn) {
            if (!gWorked && quiet > std::chrono::seconds(5)) idleLocked();
            else if (gWorked && quiet > std::chrono::seconds(30)) finishLocked(); // (building the atlas logs nothing)
        }
        if (gStatusDirty) putStatusLocked();
        flushLocked();
    } catch (...) { // never into the game's frame; and not the same again every tick
        gOpen = gLoading = gLoaded = gStatusDirty = false;
        gPending.clear();
    }
}

void writePick(nlohmann::json const& pick) {
    std::lock_guard lock(gMutex);
    putLocked("studio_pick.json", pick);
    flushLocked();
}

} // namespace tessera::game::studiolink
