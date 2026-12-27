// Tessera 菜单图形后端（源自 ModMenuBE，MIT）。DX12 不经过 D3D11On12。
#include "ui/OverlayGraphics.h"

#include "ui/OverlayFence.h"
#include "ui/OverlayTextures.h"

#include <imgui_impl_dx11.h>
#include <algorithm>
#include <utility>

namespace tessera::ui::overlay {
namespace graphics {
namespace {

struct Frame {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12Resource>         buffer;
    Uploads                       uploads;
    UINT64                        done{};
};

IDXGISwapChain* gChain{}; // 只用于辨认切换，不额外持有交换链
bool            gReady{};
bool            gResized{};
ComPtr<ID3D11Device>           gDevice11;
ComPtr<ID3D11DeviceContext>    gContext11;
ComPtr<ID3D11RenderTargetView> gRtv11;

ComPtr<ID3D12Device>              gDevice12;
ComPtr<ID3D12CommandQueue>        gQueue;
ComPtr<ID3D12CommandQueue>        gCaptured;
ComPtr<ID3D12DescriptorHeap>      gRtvHeap;
ComPtr<ID3D12GraphicsCommandList> gList;
std::vector<Frame>                 gFrames;
UINT                               gIndex{};
UINT                               gRtvStep{};
Fence                              gFence;
Textures12                         gTextures;
bool                               gRecording{};
// 游戏首次请求打开时，可能尚未有机会捕获首个 DIRECT 队列。最多再等两次 Present。
constexpr unsigned kQueueRetries = 2;
unsigned gQueueAttempts{};

D3D12_CPU_DESCRIPTOR_HANDLE rtv(UINT index) {
    auto handle = gRtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T(index) * gRtvStep;
    return handle;
}

bool initFrames(IDXGISwapChain* chain, DXGI_SWAP_CHAIN_DESC const& desc) {
    UINT const count = std::max(desc.BufferCount, 1u);
    D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, count, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    if (FAILED(gDevice12->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&gRtvHeap)))) return false;
    gRtvStep = gDevice12->GetDescriptorHandleIncrementSize(heap.Type);
    gFrames.resize(count);
    for (UINT i = 0; i < count; ++i) {
        auto& frame = gFrames[i];
        if (FAILED(gDevice12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocator))))
            return false;
        if (FAILED(chain->GetBuffer(i, IID_PPV_ARGS(&frame.buffer)))) return false;
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.Format        = desc.BufferDesc.Format;
        view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        gDevice12->CreateRenderTargetView(frame.buffer.Get(), &view, rtv(i));
    }
    if (FAILED(gDevice12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, gFrames[0].allocator.Get(), nullptr,
                                            IID_PPV_ARGS(&gList)))) return false;
    return SUCCEEDED(gList->Close()) && gFence.init(gDevice12.Get());
}

Result init12(IDXGISwapChain* chain, DXGI_SWAP_CHAIN_DESC const& desc) {
    if (FAILED(chain->GetDevice(IID_PPV_ARGS(&gQueue)))) {
        // 不能借用另一个窗口或切换设备之前捕获的队列。
        ComPtr<ID3D12Device> owner;
        if (gCaptured && SUCCEEDED(gCaptured->GetDevice(IID_PPV_ARGS(&owner))) && owner.Get() == gDevice12.Get())
            gQueue = std::move(gCaptured);
        gCaptured.Reset();
    }
    if (!gQueue) {
        gDevice12.Reset();
        return ++gQueueAttempts <= kQueueRetries ? Result::Waiting : Result::Failed;
    }
    gCaptured.Reset();
    if (!initFrames(chain, desc)) return Result::Failed;
    ImGui_ImplDX12_InitInfo info{};
    info.Device            = gDevice12.Get();
    info.CommandQueue      = gQueue.Get();
    info.NumFramesInFlight = int(gFrames.size());
    info.RTVFormat         = desc.BufferDesc.Format;
    info.DSVFormat         = DXGI_FORMAT_UNKNOWN;
    if (!gTextures.init(gDevice12.Get(), info) || !ImGui_ImplDX12_Init(&info)) return Result::Failed;
    return Result::Ready;
}

Result init(IDXGISwapChain* chain) {
    menumetrics::Scope timer{"graphics"};
    gChain = chain;
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(chain->GetDesc(&desc))) return Result::Failed;
    if (SUCCEEDED(chain->GetDevice(IID_PPV_ARGS(&gDevice12)))) return init12(chain, desc);
    gCaptured.Reset();
    if (FAILED(chain->GetDevice(IID_PPV_ARGS(&gDevice11)))) return Result::Failed;
    gDevice11->GetImmediateContext(&gContext11);
    ComPtr<ID3D11Texture2D> texture;
    if (!gContext11 || FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&texture)))
        || FAILED(gDevice11->CreateRenderTargetView(texture.Get(), nullptr, &gRtv11))
        || !ImGui_ImplDX11_Init(gDevice11.Get(), gContext11.Get())) return Result::Failed;
    return Result::Ready;
}

bool begin12(bool fontsChanged) {
    ComPtr<IDXGISwapChain3> chain;
    if (FAILED(gChain->QueryInterface(IID_PPV_ARGS(&chain)))) return false;
    gIndex = chain->GetCurrentBackBufferIndex();
    if (gIndex >= gFrames.size()) return false;
    Frame& frame = gFrames[gIndex];
    // 字体失效会连同后端缓冲一起销毁，须等待所有帧，普通帧只等待对应分配器。
    if (!gFence.waitFrame(fontsChanged ? gFence.lastSubmission() : frame.done)) return false;
    UINT64 const completed = gFence.completed();
    if (completed == UINT64_MAX) return false;
    for (auto& f : gFrames) {
        if (f.done <= completed) f.uploads.clear();
    }
    gTextures.collect(completed);
    if (fontsChanged) ImGui_ImplDX12_InvalidateDeviceObjects();
    if (!ImGui::GetIO().Fonts->TexID && !ImGui_ImplDX12_CreateDeviceObjects()) return false;
    ImGui_ImplDX12_NewFrame();
    if (FAILED(frame.allocator->Reset()) || FAILED(gList->Reset(frame.allocator.Get(), nullptr))) return false;
    gRecording = true;
    return true;
}

bool submit12() {
    Frame& frame = gFrames[gIndex];
    auto* list = gList.Get();
    transition(list, frame.buffer.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    auto target = rtv(gIndex);
    list->OMSetRenderTargets(1, &target, FALSE, nullptr);
    gTextures.bind(list);
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), list);
    transition(list, frame.buffer.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    if (FAILED(list->Close())) return false;
    ID3D12CommandList* lists[] = {list};
    gQueue->ExecuteCommandLists(1, lists);
    if (!gFence.signal(gQueue.Get())) return false;
    frame.done = gFence.lastSubmission();
    return true;
}

} // namespace

void capture(ID3D12CommandQueue* queue) {
    if (!gReady && !gCaptured && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) gCaptured = queue;
}

Result prepare(IDXGISwapChain* swapChain) {
    if (gChain && (gResized || gChain != swapChain) && !release()) return Result::Failed;
    if (gReady) return Result::Ready;
    auto const result = init(swapChain);
    gReady = result == Result::Ready;
    if (gReady) menumetrics::backend(gDevice12 != nullptr);
    if (gReady) log::info("菜单：图形后端已就绪（{}）", gDevice12 ? "D3D12" : "D3D11");
    return result;
}

bool begin(bool fontsChanged) {
    if (gDevice12) return begin12(fontsChanged);
    if (fontsChanged) ImGui_ImplDX11_InvalidateDeviceObjects();
    if (!ImGui::GetIO().Fonts->TexID && !ImGui_ImplDX11_CreateDeviceObjects()) return false;
    ImGui_ImplDX11_NewFrame();
    return true;
}

bool submit(float width, float height) {
    gRecording = false;
    if (gDevice12) return submit12();
    ID3D11RenderTargetView* target = gRtv11.Get();
    gContext11->OMSetRenderTargets(1, &target, nullptr);
    D3D11_VIEWPORT vp{0, 0, width, height, 0, 1};
    gContext11->RSSetViewports(1, &vp);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    return SUCCEEDED(gDevice11->GetDeviceRemovedReason());
}

bool dropBuffers() {
    if (!gReady || gResized) return true;
    if (gDevice12) {
        if (!gFence.drain(gDevice12.Get(), gQueue.Get(), false)) return false;
        for (auto& frame : gFrames) frame.buffer.Reset();
    } else {
        gContext11->OMSetRenderTargets(0, nullptr, nullptr);
        gRtv11.Reset();
        gContext11->Flush();
    }
    // 缓冲数、格式、设备都可能已变。下一次 Present 在渲染线程重建后端。
    gResized = true;
    return true;
}

bool release(bool uninstall) {
    gCaptured.Reset();
    if (!gChain) return true;
    if (gDevice12 && !gFence.drain(gDevice12.Get(), gQueue.Get(), uninstall)) return false;
    gRecording = false;
    if (gReady) {
        ui::onDeviceLost();
        if (gDevice12) ImGui_ImplDX12_Shutdown();
        else ImGui_ImplDX11_Shutdown();
        gReady = false;
    }
    gList.Reset();
    gFrames.clear();
    gTextures.reset();
    gFence.reset();
    gRtvHeap.Reset();
    gQueue.Reset();
    gDevice12.Reset();
    if (gRtv11) {
        gContext11->OMSetRenderTargets(0, nullptr, nullptr);
        gRtv11.Reset();
        gContext11->Flush();
    }
    gContext11.Reset();
    gDevice11.Reset();
    gChain = nullptr;
    gResized = false;
    gQueueAttempts = 0;
    return true;
}

} // namespace graphics

ImTextureID createTexture(void const* rgba, int width, int height, bool* slotFull) {
    using namespace graphics;
    if (slotFull) *slotFull = false;
    if (!rgba || width <= 0 || height <= 0 || !gReady) return 0;
    if (!gDevice12) return createTexture11(gDevice11.Get(), rgba, UINT(width), UINT(height));
    if (!gRecording) return 0;
    bool full = false;
    auto result = gTextures.create(gDevice12.Get(), gList.Get(), gFrames[gIndex].uploads, rgba, UINT(width), UINT(height), full);
    if (slotFull) *slotFull = full;
    return result;
}

void releaseTexture(ImTextureID texture) {
    using namespace graphics;
    if (!texture) return;
    if (gDevice12) gTextures.retire(texture, gFence.lastSubmission());
    else reinterpret_cast<ID3D11ShaderResourceView*>(texture)->Release();
}

} // namespace tessera::ui::overlay
