// 结构层日志门面（**不依赖 Rupina 的 Diag.h**）。
//
// 为什么：StructGen 要能被任意插件当静态库链接，不能反过来 include 上位项目的日志设施。
// 这里给两种后端，由构建开关选择：
//
//   · 生产（默认）：`setLogSink()` 装一个 `void(LogLevel, std::string_view)` 函数指针；
//     没装 sink 时**静默丢弃**（库不该往别人的控制台写东西）。Rupina 在 `Mod::load()` 里
//     把 sink 接到自己的 `logInfo`/`logDebug`，日志内容与迁移前一致。
//   · 测试（`STRUCTGEN_TEST_LOGGING`）：直接把 `rupina::logInfo/logDebug/logSampleEvery`
//     转发给 Rupina 的测试替身（`tests/fill_harness/stub/Diag.h`），保持探针的日志行数/
//     首参字面量/采样间隔口径不变。
//
// 用法（任意插件）：
//     structgen::setLogSink(&mySink);           // 或 rupina::structures::setLogSink
//     structgen::logInfo("[struct] 就绪 | {}", n);
#pragma once

#include <cstdint>
#include <utility>

namespace rupina::structures {

// 日志节流（与 Rupina DiagThrottle.h 同一口径）：前 kLogFirstAlways 条必打，之后每 every 条打一条。
inline constexpr uint32_t kLogFirstAlways = 5;

[[nodiscard]] uint32_t logSampleEvery() noexcept;

[[nodiscard]] inline bool logSampleWanted(uint64_t seq, uint32_t every) noexcept {
    if (seq <= kLogFirstAlways) return true;
    return every > 0 && seq % every == 0;
}

// 单个日志点的计数器：tick() 自增序号并回答"要不要打"。
class LogThrottle {
public:
    [[nodiscard]] bool tick(uint32_t every) noexcept { return logSampleWanted(++mSeq, every); }

    void     reset() noexcept { mSeq = 0; }
    uint64_t seen() const noexcept { return mSeq; }

private:
    uint64_t mSeq = 0;
};

} // namespace rupina::structures

#if defined(STRUCTGEN_TEST_LOGGING)

#include "Diag.h"

namespace rupina::structures {

template <class... Args>
inline void logInfo(Args&&... args) {
    ::rupina::logInfo(std::forward<Args>(args)...);
}

template <class... Args>
inline void logDebug(Args&&... args) {
    ::rupina::logDebug(std::forward<Args>(args)...);
}

// 采样间隔沿用测试替身（探针按它统计日志行数）。
inline uint32_t logSampleEvery() noexcept { return ::rupina::logSampleEvery(); }

} // namespace rupina::structures

#else

#include <string_view>

#include <fmt/format.h>

namespace rupina::structures {

enum class LogLevel : uint8_t {
    Info  = 0, // 始终值得记录的降级/状态（Rupina 里对应 logInfo）
    Debug = 1, // 只在 debug 构建可见的细节（Rupina 里对应 logDebug）
};

// 日志接收器：函数指针（不是 std::function）—— 不跨翻译单元持有堆对象，装/卸都是原子的。
using LogSink = void (*)(LogLevel level, std::string_view message) noexcept;

// 装/卸 sink。传 nullptr = 丢弃所有日志（默认）。线程安全：任意线程可调用。
void setLogSink(LogSink sink) noexcept;

// 采样间隔（对应宿主的 logEveryChunks；0 允许 = 只打"前 kLogFirstAlways 条"）。
void setLogSampleEvery(uint32_t every) noexcept;

namespace detail {

void emitLogLine(LogLevel level, std::string_view message) noexcept;

} // namespace detail

template <class... Args>
inline void logInfo(fmt::format_string<Args...> format, Args&&... args) {
    detail::emitLogLine(LogLevel::Info, fmt::vformat(format, fmt::make_format_args(args...)));
}

template <class... Args>
inline void logDebug(fmt::format_string<Args...> format, Args&&... args) {
    detail::emitLogLine(LogLevel::Debug, fmt::vformat(format, fmt::make_format_args(args...)));
}

} // namespace rupina::structures

#endif
