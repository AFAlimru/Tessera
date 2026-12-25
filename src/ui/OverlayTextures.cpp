// 菜单图标：上传与本帧绘制共用一个命令列表，资源和描述符按提交的围栏值回收。
#include "ui/OverlayTextures.h"

#include <cstdint>
#include <cstring>
#include <utility>

namespace tessera::ui::overlay::graphics {
namespace {

constexpr DXGI_FORMAT kIconFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr UINT        kPixelBytes = sizeof(std::uint32_t); // RGBA8

ComPtr<ID3D12Resource> makeTexture(ID3D12Device* device, UINT width, UINT height) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width            = width;
    desc.Height           = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.Format           = kIconFormat;
    desc.SampleDesc.Count = 1;
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
    ComPtr<ID3D12Resource> texture;
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                               nullptr, IID_PPV_ARGS(&texture)))) return {};
    return texture;
}

ComPtr<ID3D12Resource> makeUpload(ID3D12Device* device, D3D12_RESOURCE_DESC const& texture,
                                  D3D12_PLACED_SUBRESOURCE_FOOTPRINT& layout, void const* rgba) {
    D3D12_RESOURCE_DESC desc{};
    device->GetCopyableFootprints(&texture, 0, 1, 0, &layout, nullptr, nullptr, &desc.Width);
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD};
    ComPtr<ID3D12Resource> upload;
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                               nullptr, IID_PPV_ARGS(&upload)))) return {};
    D3D12_RANGE const noRead{};
    void*             mapped{};
    if (FAILED(upload->Map(0, &noRead, &mapped))) return {};
    auto* const  dst = static_cast<char*>(mapped) + layout.Offset;
    auto const*  src = static_cast<char const*>(rgba);
    size_t const row = size_t(texture.Width) * kPixelBytes;
    for (size_t y = 0; y < texture.Height; ++y) {
        std::memcpy(dst + y * layout.Footprint.RowPitch, src + y * row, row);
    }
    upload->Unmap(0, nullptr);
    return upload;
}

} // namespace

ImTextureID createTexture11(ID3D11Device* device, void const* rgba, UINT width, UINT height) {
    if (!device) return 0;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = width;
    desc.Height           = height;
    desc.MipLevels        = 1;
    desc.ArraySize        = 1;
    desc.Format           = kIconFormat;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{rgba, width * kPixelBytes, 0};
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(device->CreateTexture2D(&desc, &data, &texture))) return 0;
    ID3D11ShaderResourceView* srv{};
    if (FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &srv))) return 0;
    return reinterpret_cast<ImTextureID>(srv);
}

void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource   = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = from;
    barrier.Transition.StateAfter  = to;
    list->ResourceBarrier(1, &barrier);
}

bool Textures12::init(ID3D12Device* device, ImGui_ImplDX12_InitInfo& info) {
    D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kSlots,
                                    D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&mHeap)))) return false;
    mStep = device->GetDescriptorHandleIncrementSize(desc.Type);
    info.SrvDescriptorHeap = mHeap.Get();
    info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* init, D3D12_CPU_DESCRIPTOR_HANDLE* cpu,
                                    D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
        *cpu = init->SrvDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
        *gpu = init->SrvDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
    };
    info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE) {};
    return true;
}

void Textures12::bind(ID3D12GraphicsCommandList* list) const {
    ID3D12DescriptorHeap* heaps[] = {mHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
}

ImTextureID Textures12::create(ID3D12Device* device, ID3D12GraphicsCommandList* list, Uploads& uploads,
                               void const* rgba, UINT width, UINT height, bool& slotFull) {
    slotFull = false;
    UINT slot = 1;
    while (slot < kSlots && mSlots[slot].resource) ++slot;
    if (slot == kSlots) {
        slotFull = true;
        return 0;
    }

    auto texture = makeTexture(device, width, height);
    if (!texture) return 0;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    auto upload = makeUpload(device, texture->GetDesc(), src.PlacedFootprint, rgba);
    if (!upload) return 0;
    src.pResource = upload.Get();
    uploads.push_back(std::move(upload));
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = texture.Get();
    dst.Type      = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    transition(list, texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format                  = kIconFormat;
    srv.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels     = 1;
    auto cpu = mHeap->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += SIZE_T(slot) * mStep;
    device->CreateShaderResourceView(texture.Get(), &srv, cpu);
    mSlots[slot].resource = std::move(texture);
    return ImTextureID(mHeap->GetGPUDescriptorHandleForHeapStart().ptr + UINT64(slot) * mStep);
}

void Textures12::retire(ImTextureID id, UINT64 lastSubmission) {
    if (!mHeap || !id) return;
    UINT64 const offset = UINT64(id) - mHeap->GetGPUDescriptorHandleForHeapStart().ptr;
    if (offset % mStep || offset / mStep >= kSlots) return;
    Slot& slot = mSlots[size_t(offset / mStep)];
    if (!slot.resource) return;
    // prepareFrame 只登记最后可能引用它的帧；不在释放循环中等 GPU 或复用描述符。
    slot.retireAfter = lastSubmission;
    mRetiring = true;
}

void Textures12::collect(UINT64 completed) {
    if (!mRetiring) return;
    mRetiring = false;
    for (auto& slot : mSlots) {
        if (!slot.retireAfter) continue;
        if (slot.retireAfter <= completed) slot = {};
        else mRetiring = true;
    }
}

void Textures12::reset() {
    for (auto& slot : mSlots) slot = {};
    mRetiring = false;
    mHeap.Reset();
}

} // namespace tessera::ui::overlay::graphics
