#include "ui/MenuMetrics.h"
#include "game/Engine.h"
#include "ui/UiCommon.h"

#include <array>
#include <atomic>
#include <mutex>

namespace tessera::ui::menumetrics {
namespace {
struct Stage {
    std::string_view name;
    double ms{};
    unsigned calls{};
};
struct Sample {
    Clock::time_point start{}, close{};
    Clock::time_point pageStart{};
    int tab{-1};
    Entry entry{};
    char const* backend{"none"};
    double globalFirst{-1};
    unsigned reused{}, pageSwitches{}, slotFull{};
    double first{-1}, editable{-1}, icons{-1};
    unsigned total{}, visible{};
    bool ready{}, drawn{};
    std::array<Stage, 9> stages{{{"install"}, {"graphics"}, {"catalog"}, {"global_batch"}, {"global_icon"},
                                  {"decode"}, {"upload"}, {"font_build"}, {"gpu_wait"}}};
};
Sample sample;
std::mutex mutex;
std::atomic<std::uint64_t> current{};
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
} // namespace

void begin(Entry entry) {
    if (!game::debugLogging()) return;
    std::lock_guard lock(mutex);
    static std::uint64_t serial{};
    sample = {};
    sample.entry = entry;
    sample.start = Clock::now();
    current = ++serial;
}

void pauseLayout(Clock::time_point start, bool reused) {
    // 原生暂停页与 Tessera 窗口分别计时；避免在资源钩子内逐次刷磁盘。
    if (!game::debugLogging()) return;
    static std::atomic<unsigned> requests{};
    auto const count = ++requests;
    if (!reused || count % 64 == 0) log::info("pause_layout requests={} cached={} ms={:.3f}", count, reused, elapsed(start));
}
void backend(bool dx12) {
    if (!current) return;
    std::lock_guard lock(mutex);
    sample.backend = dx12 ? "dx12" : "dx11";
}
void catalog(unsigned reused) {
    if (!current) return;
    std::lock_guard lock(mutex);
    sample.reused = reused;
}
void page(int tab) {
    if (!current) return;
    std::lock_guard lock(mutex);
    if (sample.tab == tab) return;
    if (sample.tab >= 0) ++sample.pageSwitches;
    sample.tab = tab;
    sample.pageStart = Clock::now();
    sample.ready = sample.drawn = false;
}

void slotFull() {
    if (!current) return;
    std::lock_guard lock(mutex);
    ++sample.slotFull;
}

Scope::Scope(std::string_view stage) : mStage(stage), mId(current.load()) {
    if (mId) mStart = Clock::now();
}
Scope::~Scope() {
    if (!mId) return;
    double const ms = elapsed(mStart);
    std::lock_guard lock(mutex);
    if (current != mId) return;
    for (auto& stage : sample.stages) if (stage.name == mStage) {
        ++stage.calls;
        stage.ms += ms;
        break;
    }
}

void ready(bool editable, bool visibleIconsReady, unsigned rows, unsigned visible) {
    if (!current) return;
    std::lock_guard lock(mutex);
    sample.ready = editable;
    sample.drawn = visibleIconsReady;
    if (editable && sample.editable < 0) { sample.total = rows; sample.visible = visible; }
}

void submitted() {
    if (!current) return;
    std::lock_guard lock(mutex);
    if (sample.close != Clock::time_point{}) return;
    auto const ms = elapsed(sample.start);
    if (sample.first < 0) sample.first = ms;
    if (sample.ready && sample.editable < 0) sample.editable = ms;
    if (sample.ready && sample.drawn && sample.icons < 0) sample.icons = ms;
    if (sample.ready && sample.tab == 1 && sample.globalFirst < 0) sample.globalFirst = elapsed(sample.pageStart);
}

void closing() {
    if (!current) return;
    std::lock_guard lock(mutex);
    sample.close = Clock::now();
}

void released() {
    if (!current) return;
    std::unique_lock lock(mutex);
    auto const id = current.exchange(0);
    auto const saved = sample;
    lock.unlock();
    auto const closeMs = saved.close == Clock::time_point{} ? -1.0 : elapsed(saved.close);
    std::string stages;
    for (auto const& stage : saved.stages) stages += std::format(" {}={:.2f}/{}", stage.name, stage.ms, stage.calls);
    constexpr std::array entries{"f3p", "pause", "modmenu", "test"};
    log::info("menu_perf id={} first_ms={:.2f} editable_ms={:.2f} icons_ms={:.2f} close_ms={:.2f} rows={} visible={} "
              "entry={} backend={} cold={} tab={} switches={} global_ms={:.2f} reused={} slot_full={} ms/count:{}",
              id, saved.first, saved.editable, saved.icons, closeMs, saved.total, saved.visible,
              entries[static_cast<size_t>(saved.entry)], saved.backend, id == 1, saved.tab,
              saved.pageSwitches, saved.globalFirst, saved.reused, saved.slotFull, stages);
}
} // namespace tessera::ui::menumetrics
