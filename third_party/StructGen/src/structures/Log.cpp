// 结构层日志门面的生产后端：一个原子函数指针 + 采样间隔。
//
// 测试变体（STRUCTGEN_TEST_LOGGING）不实例化任何东西：那份后端在 Log.h 里直接转发给 Rupina
// 的测试替身，Log.cpp 被宏包成空翻译单元，保证两种变体共用同一份文件清单。
#include "structures/Log.h"

#if !defined(STRUCTGEN_TEST_LOGGING)

#include <atomic>

namespace rupina::structures {
namespace {

std::atomic<LogSink>  gSink{nullptr};
std::atomic<uint32_t> gSampleEvery{1};

} // namespace

void setLogSink(LogSink sink) noexcept { gSink.store(sink, std::memory_order_release); }

void setLogSampleEvery(uint32_t every) noexcept { gSampleEvery.store(every, std::memory_order_release); }

uint32_t logSampleEvery() noexcept { return gSampleEvery.load(std::memory_order_acquire); }

namespace detail {

void emitLogLine(LogLevel level, std::string_view message) noexcept {
    LogSink const sink = gSink.load(std::memory_order_acquire);
    if (sink == nullptr) return; // 没装 sink = 静默：库不替宿主决定日志去哪
    sink(level, message);
}

} // namespace detail

} // namespace rupina::structures

#endif
