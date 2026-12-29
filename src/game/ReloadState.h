#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace tessera::game::reload {

// 游戏线程推进；图集回调只能完成它拿到的那一代，不能唤醒超时后的下一次重载。
class ReloadState {
public:
    using Clock = std::chrono::steady_clock;
    using Ticket = std::uint64_t;
    enum class Phase { Idle, Cover, Baking, Atlas, Settling };
    enum class AtlasResult { Waiting, Ready, Late };

    // A big pack can keep the game busy for minutes. After this long the player gets the game back (the
    // loading screen goes), but the atlas is still waited for: without what follows it, the world would
    // stay drawn with the old atlas's places. By the clock: counted in frames, a fast PC gave up early.
    static constexpr auto kPatience = std::chrono::seconds(60);
    static constexpr int kWarmupFrames = 3;

    Phase phase() const { return mPhase; }
    void request() { mRequested.store(true); }

    // 菜单和 Studio 可合并排队；快捷键仅在空闲时受理。
    bool takeRequest(bool pressed) {
        if (mPhase != Phase::Idle && !late()) return false;
        return mRequested.exchange(false) || pressed;
    }

    void waitForCover() { mPhase = Phase::Cover; }
    void beginBake() { mPhase = Phase::Baking; }

    bool late() const { return mPhase == Phase::Atlas && mLate; }

    void beginAtlas(Clock::time_point now) {
        mPhase = Phase::Atlas;
        mFrames = 0;
        mAtlasStart = now;
        mLate = false;
        mAtlas.store(++mSerial, std::memory_order_release);
    }

    // 票号为零表示不等待图集。回调不能直接访问主线程的阶段或计时器。
    Ticket atlasTicket() const { return mAtlas.load(std::memory_order_acquire); }
    void atlasFinished(Ticket ticket) {
        if (ticket) mAtlas.compare_exchange_strong(ticket, 0, std::memory_order_acq_rel);
    }

    // Late: once, when the wait gets long.
    AtlasResult pollAtlas(Clock::time_point now) {
        if (mPhase != Phase::Atlas) return AtlasResult::Waiting;
        if (mFrames < kWarmupFrames) {
            ++mFrames;
            return AtlasResult::Waiting;
        }
        if (atlasTicket()) {
            if (mLate || now - mAtlasStart < kPatience) return AtlasResult::Waiting;
            mLate = true;
            return AtlasResult::Late;
        }
        mPhase = Phase::Idle;
        return AtlasResult::Ready;
    }

    // 实体定义晚于地形就绪；两次刷新皮肤完成且过了保护期后，才能再次重载。
    void beginSettling(Clock::time_point now) {
        mPhase = Phase::Settling;
        mSkinStart = now;
        mPass = 0;
    }

    std::optional<std::size_t> pollSkin(Clock::time_point now) {
        if (mPhase != Phase::Settling) return std::nullopt;
        auto const elapsed = now - mSkinStart;
        std::optional<std::size_t> pass;
        if (mPass < kSkinDelays.size() && elapsed > kSkinDelays[mPass]) pass = ++mPass;
        if (mPass == kSkinDelays.size() && elapsed >= kCooldown) mPhase = Phase::Idle;
        return pass;
    }

    void abort() {
        mAtlas.store(0, std::memory_order_release);
        mPhase = Phase::Idle;
    }

    void reset() {
        abort();
        mRequested.store(false);
        // 不重置票号序列，避免重新安装后旧回调撞号。
    }

private:
    static constexpr std::array kSkinDelays{std::chrono::seconds(2), std::chrono::seconds(6)};
    static constexpr auto kCooldown = std::chrono::seconds(8);
    std::atomic<bool> mRequested{false};
    std::atomic<Ticket> mAtlas{0};
    Ticket mSerial = 0;
    Phase mPhase = Phase::Idle;
    int mFrames = 0;
    bool mLate = false;
    Clock::time_point mAtlasStart{};
    Clock::time_point mSkinStart{};
    std::size_t mPass = 0;
};

} // namespace tessera::game::reload
