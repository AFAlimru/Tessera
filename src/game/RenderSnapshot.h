#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

namespace tessera::game {

// 每个渲染子系统只有一个发布者。线程只记住弱引用，不让休眠线程保活旧图集和网格。
template <class T>
class RenderSnapshot {
    using Ptr = std::shared_ptr<T const>;
    std::mutex mMutex;
    Ptr mValue;
    std::atomic<std::uint64_t> mRevision{1};

public:
    struct Reader {
        std::uint64_t revision{};
        std::weak_ptr<T const> value;
        bool empty{true};
    };

    void publish(Ptr value) {
        std::lock_guard lock(mMutex);
        mValue.swap(value); // 旧快照在锁外析构。
        mRevision.fetch_add(1, std::memory_order_release);
    }

    // Reader 由单个线程独占并固定配对到本发布者。即使重入时换代，外层也持有自己的强引用。
    Ptr read(Reader& reader) {
        if (reader.revision == revision()) {
            if (reader.empty) return {};
            if (auto pinned = reader.value.lock()) return pinned;
        }
        std::lock_guard lock(mMutex);
        reader.value = mValue;
        reader.empty = !mValue;
        reader.revision = mRevision.load(std::memory_order_relaxed);
        return mValue;
    }

    std::uint64_t revision() const { return mRevision.load(std::memory_order_acquire); }
};

} // namespace tessera::game
