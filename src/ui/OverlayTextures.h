// Tessera 菜单内部图形资源。只由持有渲染锁的绘制、回收路径访问。
#pragma once

#include "ui/Overlay.h"

#include <d3d11.h>
#include <d3d12.h>
#include <imgui_impl_dx12.h>
#include <wrl/client.h>

#include <array>
#include <vector>

namespace tessera::ui::overlay::graphics {

using Microsoft::WRL::ComPtr;
using Uploads = std::vector<ComPtr<ID3D12Resource>>;

ImTextureID createTexture11(ID3D11Device* device, void const* rgba, UINT width, UINT height);
void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to);

class Textures12 {
public:
    bool init(ID3D12Device* device, ImGui_ImplDX12_InitInfo& info);
    void bind(ID3D12GraphicsCommandList* list) const;
    ImTextureID create(ID3D12Device* device, ID3D12GraphicsCommandList* list, Uploads& uploads,
                       void const* rgba, UINT width, UINT height, bool& slotFull);
    void retire(ImTextureID id, UINT64 lastSubmission);
    void collect(UINT64 completed);
    void reset(); // 调用方已确认 GPU 完成或设备被移除

private:
    struct Slot {
        ComPtr<ID3D12Resource> resource;
        UINT64                 retireAfter{};
    };

    // 沿用原有堆容量；ImGui 1.91 的字体独占第 0 个描述符。
    static constexpr UINT kSlots = 256;
    ComPtr<ID3D12DescriptorHeap> mHeap;
    UINT                         mStep{};
    std::array<Slot, kSlots>     mSlots{};
    bool                         mRetiring{};
};

} // namespace tessera::ui::overlay::graphics
