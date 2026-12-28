#pragma once

#include <atomic>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

namespace tessera::game::reload {

// 仅游戏线程提交、轮询和停止。首次重载才建线程；忙时不排队，重载请求由调度器合并。
class ReloadBake {
public:
    using Progress = std::function<void(float)>;
    using Task = std::function<void(Progress const&)>;

    bool start(Task task) {
        if (mBusy || !task) return false;
        if (!mWorker.joinable()) mWorker = std::jthread(std::bind_front(&ReloadBake::run, this));
        mProgress.store(0.f, std::memory_order_relaxed);
        {
            std::lock_guard lock(mMutex);
            mPending = std::move(task);
        }
        mBusy = true;
        mWake.notify_one();
        return true;
    }

    bool busy() const { return mBusy; }
    float progress() const { return mProgress.load(std::memory_order_relaxed); }

    // 完成标志发布后才取结果；帧内既不等待工作线程退出，也不获取任务锁。
    bool poll() {
        if (!mBusy || !mDone.exchange(false, std::memory_order_acquire)) return false;
        mBusy = false;
        if (auto error = std::exchange(mError, {})) std::rethrow_exception(error);
        return true;
    }

    void stop() {
        if (mWorker.joinable()) {
            mWorker.request_stop();
            mWorker.join();
        }
        mPending = {};
        mError = {};
        mDone.store(false, std::memory_order_relaxed);
        mBusy = false;
    }

private:
    // 任务内部可能并行上报，工作线程不直接调用游戏界面。尚未取出的任务可取消；
    // 已进入 prebake 的任务不能中断，必须在资源管理器和 Java 包钩子有效时等它返回。
    void run(std::stop_token stop) {
        while (!stop.stop_requested()) {
            Task task;
            {
                std::unique_lock lock(mMutex);
                mWake.wait(lock, stop, [this] { return bool(mPending); });
                if (stop.stop_requested()) return;
                task.swap(mPending);
            }
            try {
                task([this](float value) { mProgress.store(value, std::memory_order_relaxed); });
            } catch (std::exception const&) {
                mError = std::current_exception();
            }
            task = {};
            mDone.store(true, std::memory_order_release);
        }
    }

    bool mBusy = false;
    std::atomic<bool> mDone{false};
    std::atomic<float> mProgress{0.f};
    std::exception_ptr mError;
    std::mutex mMutex;
    std::condition_variable_any mWake;
    Task mPending;
    std::jthread mWorker; // 最后构造，最先析构
};

} // namespace tessera::game::reload
