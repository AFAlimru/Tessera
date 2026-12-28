// Tessera 菜单专用 DX12 围栏；一次提交对应一个值，释放时不再插入空提交。
#pragma once

#include "ui/MenuMetrics.h"
#include "ui/UiCommon.h"

#include <d3d12.h>
#include <wrl/client.h>

namespace tessera::ui::overlay::graphics {

class Fence {
public:
    bool init(ID3D12Device* device) {
        if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mFence)))) return false;
        mEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        return mEvent != nullptr;
    }

    UINT64 lastSubmission() const { return mLast; }
    UINT64 completed() const { return mFence->GetCompletedValue(); }

    bool signal(ID3D12CommandQueue* queue) {
        // ExecuteCommandLists 已执行，即使 Signal 失败也不能丢失此帧的所有权。
        ++mLast;
        mUnsignaled = FAILED(queue->Signal(mFence.Get(), mLast));
        return !mUnsignaled;
    }

    bool waitFrame(UINT64 target) {
        if (wait(target, kFrameWaitMs)) return true;
        mPollOnly = true;
        return false;
    }

    bool drain(ID3D12Device* device, ID3D12CommandQueue* queue, bool uninstall) {
        if (!mLast) return true;
        if (mUnsignaled) mUnsignaled = FAILED(queue->Signal(mFence.Get(), mLast));
        // 超时后的正常 Present 只轮询，避免在每一帧重复阻塞游戏。
        if (!mUnsignaled && wait(mLast, mPollOnly && !uninstall ? 0 : kDrainWaitMs)) return true;
        if (completed() == UINT64_MAX || FAILED(device->GetDeviceRemovedReason())) {
            log::warn("菜单：DX12 设备已移除，丢弃其失效的图形资源");
            return true;
        }
        if (!mPollOnly || uninstall) log::error("菜单：DX12 提交尚未完成，保留在途资源（围栏 {}）", mLast);
        mPollOnly = true;
        return false;
    }

    void reset() {
        mFence.Reset();
        if (mEvent) CloseHandle(mEvent);
        mEvent      = nullptr;
        mLast       = 0;
        mUnsignaled = false;
        mPollOnly   = false;
    }

private:
    // 沿用原菜单的帧复用、退出等待上限（毫秒）。
    static constexpr DWORD kFrameWaitMs = 1000;
    static constexpr DWORD kDrainWaitMs = 2000;

    bool wait(UINT64 target, DWORD timeout) {
        UINT64 const current = completed();
        if (current == UINT64_MAX) return false; // D3D12 设备被移除，不可继续新帧
        if (current >= target) return true;
        if (!timeout || FAILED(mFence->SetEventOnCompletion(target, mEvent))) return false;
        menumetrics::Scope timer{"gpu_wait"};
        if (WaitForSingleObject(mEvent, timeout) != WAIT_OBJECT_0) return false;
        // 事件可能来自之前超时的等待；不能据此直接复用分配器。
        UINT64 const value = completed();
        return value != UINT64_MAX && value >= target;
    }

    Microsoft::WRL::ComPtr<ID3D12Fence> mFence;
    HANDLE mEvent{};
    UINT64 mLast{};
    bool   mUnsignaled{};
    bool   mPollOnly{};
};

} // namespace tessera::ui::overlay::graphics
