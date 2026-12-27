#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

namespace tessera::ui::menumetrics {
using Clock = std::chrono::steady_clock;
enum class Entry { Hotkey, Pause, ModMenu, Test };
void begin(Entry entry = Entry::Test);
void backend(bool dx12);
void catalog(unsigned reused);
void page(int tab);
void slotFull();
void pauseLayout(Clock::time_point start, bool reused);
void ready(bool editable, bool visibleIconsReady, unsigned rows, unsigned visible);
void submitted();
void closing();
void released();
class Scope {
public:
    explicit Scope(std::string_view stage);
    ~Scope();
    Scope(Scope const&) = delete;
    Scope& operator=(Scope const&) = delete;
private:
    std::string_view mStage;
    std::uint64_t mId{};
    Clock::time_point mStart{};
};
} // namespace tessera::ui::menumetrics
