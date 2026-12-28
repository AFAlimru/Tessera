// 源自 ModMenuBE 的叠加层（MIT，同一作者），使用 LeviLamina 的钩子。
#include "ui/Overlay.h"

#include "ui/Fonts.h"
#include "ui/MenuMetrics.h"
#include "ui/OverlayGraphics.h"
#include "ui/UiCommon.h"

#include <imm.h>
#include <imgui_impl_win32.h>
#include <wrl/client.h>

#include <atomic>
#include <mutex>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace tessera::ui {
void graphicsFailed();
}

namespace tessera::ui::overlay {

// 与游戏头文件隔离，避免与系统 D3D12 头文件冲突。
bool installInputGuard();
void uninstallInputGuard();
bool llHook(void* target, void* detour, void** original);
void llUnhook(void* target, void* detour);

namespace {

using PresentFn        = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn       = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, DXGI_PRESENT_PARAMETERS const*);
using ResizeBuffersFn  = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ResizeBuffers1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, UINT const*,
                                                     IUnknown* const*);
using ExecuteCommandListsFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
using SetCursorPosFn        = BOOL(WINAPI*)(int, int);
using ClipCursorFn          = BOOL(WINAPI*)(RECT const*);

constexpr size_t kPresentIndex             = 8;
constexpr size_t kResizeBuffersIndex       = 13;
constexpr size_t kPresent1Index            = 22;
constexpr size_t kResizeBuffers1Index      = 39;
constexpr size_t kExecuteCommandListsIndex = 10;

PresentFn             oPresent{};
Present1Fn            oPresent1{};
ResizeBuffersFn       oResizeBuffers{};
ResizeBuffers1Fn      oResizeBuffers1{};
ExecuteCommandListsFn oExecuteCommandLists{};
SetCursorPosFn        oSetCursorPos{};
ClipCursorFn          oClipCursor{};

std::vector<std::pair<void*, void*>> gHookTargets; // 目标、替换函数
std::atomic<bool>    gInstalled{false};
std::recursive_mutex gRenderMutex;
bool                 gReleasePending{};
HWND                 gWindow{};
WNDPROC              gOriginalWndProc{};

// 窗口线程只入队，渲染线程才访问 ImGui。
struct QueuedMessage {
    UINT   msg;
    WPARAM wParam;
    LPARAM lParam;
};
std::mutex                 gMessageMutex;
std::vector<QueuedMessage> gMessages;

// Render thread. ImGui sees nothing while the window is closed, so when it opens again the pointer
// would still be where it last was (on Done, say) and the click that opened the window, its button
// still down, would press what is there: the window closed at once. Each opening starts afresh, and
// the mouse buttons count only once they have all been let go.
bool gFreshInput   = true;
bool gAwaitRelease = false;

bool anyMouseButtonDown() {
    for (int const vk : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON})
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    return false;
}

bool isMousePress(UINT msg) {
    return msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK
        || msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK || msg == WM_XBUTTONDOWN || msg == WM_XBUTTONDBLCLK;
}

void startInput() {
    if (!gFreshInput) return;
    gFreshInput   = false;
    gAwaitRelease = true;
    ImGuiIO& io   = ImGui::GetIO();
    io.ClearEventsQueue();
    io.ClearInputKeys(); // a key let go while the window was closed (Esc) would stay down
    io.ClearInputMouse();
    if (POINT p{}; GetCursorPos(&p) && ScreenToClient(gWindow, &p)) io.AddMousePosEvent(float(p.x), float(p.y));
}

// 游戏默认不关联输入法上下文，文本框获得焦点时临时关联。
constexpr UINT kImeMessage = WM_APP + 0x4D4D;
bool           gImeRequested = false;
bool           gImeForced    = false;

void setImeEnabled(HWND hwnd, bool on) {
    if (on) {
        if (HIMC himc = ImmGetContext(hwnd)) {
            ImmReleaseContext(hwnd, himc);
            return;
        }
        gImeForced = ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT) != FALSE;
        log::info("overlay: IME context attached for text input: {}", gImeForced);
    } else if (gImeForced) {
        ImmAssociateContext(hwnd, nullptr);
        gImeForced = false;
    }
}

void requestIme(bool on) {
    if (on == gImeRequested || !gWindow) return;
    gImeRequested = on;
    PostMessageW(gWindow, kImeMessage, on ? 1 : 0, 0);
}

void queueMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    std::lock_guard lock(gMessageMutex);
    if (gMessages.size() < 4096) gMessages.push_back({msg, wParam, lParam});
}

void drainMessages() {
    std::vector<QueuedMessage> pending;
    {
        std::lock_guard lock(gMessageMutex);
        pending.swap(gMessages);
    }
    for (auto const& m : pending) {
        if (gAwaitRelease && isMousePress(m.msg)) continue;
        if (m.msg == WM_CHAR && m.wParam >= 0x80 && (m.wParam < 0xD800 || m.wParam > 0xDFFF)) {
            wchar_t w = wchar_t(m.wParam);
            char    utf8[8]{};
            if (int n = WideCharToMultiByte(CP_UTF8, 0, &w, 1, utf8, sizeof(utf8), nullptr, nullptr); n > 0)
                ui::fonts::note(std::string_view(utf8, size_t(n)));
        }
        ImGui_ImplWin32_WndProcHandler(gWindow, m.msg, m.wParam, m.lParam);
    }
}

// 其他窗口过程可能截走按键消息，前台时直接轮询，ImGui 会去重。
void pollMouseButtons() {
    if (gAwaitRelease) {
        if (anyMouseButtonDown()) return;
        gAwaitRelease = false;
    }
    HWND const fg = GetForegroundWindow();
    if (!gWindow || (fg != gWindow && !IsChild(fg, gWindow) && !IsChild(gWindow, fg))) return;
    bool const swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    int const  left = swapped ? VK_RBUTTON : VK_LBUTTON, right = swapped ? VK_LBUTTON : VK_RBUTTON;
    ImGuiIO&   io   = ImGui::GetIO();
    io.AddMouseButtonEvent(0, (GetAsyncKeyState(left) & 0x8000) != 0);
    io.AddMouseButtonEvent(1, (GetAsyncKeyState(right) & 0x8000) != 0);
    io.AddMouseButtonEvent(2, (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0);
}

LRESULT CALLBACK wndProcHook(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

void reportWindowChain() {
    static LONG_PTR last = 0;
    LONG_PTR const  top  = GetWindowLongPtrW(gWindow, GWLP_WNDPROC);
    if (top == last) return;
    last = top;
    if (top == reinterpret_cast<LONG_PTR>(&wndProcHook)) {
        log::info("overlay: Tessera's window procedure is first in the chain");
        return;
    }
    HMODULE owner = nullptr;
    wchar_t name[MAX_PATH]{};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(top), &owner))
        GetModuleFileNameW(owner, name, MAX_PATH);
    char utf8[MAX_PATH * 3]{};
    WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof(utf8), nullptr, nullptr);
    log::info("overlay: {} is in front of Tessera's window procedure (sees messages first)", utf8);
}

void beforeResize() {
    std::lock_guard lock(gRenderMutex);
    if (!graphics::dropBuffers()) gReleasePending = true;
}

LRESULT CALLBACK wndProcHook(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN && wParam == VK_F11) beforeResize();
    if (msg == kImeMessage) {
        setImeEnabled(hwnd, wParam != 0);
        return 0;
    }
    if (ui::handleWindowMessage(msg, wParam, lParam)) return 0;

    if (ui::wantsFrame() && msg != WM_SETCURSOR && msg != WM_INPUT) queueMessage(msg, wParam, lParam);
    if (ui::blocksGameInput()) {
        if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        // 由 DefWindowProc 清理原始输入，并把输入法提交的字符转成 WM_CHAR。
        if (msg == WM_INPUT || msg == WM_IME_CHAR || msg == WM_IME_COMPOSITION
            || msg == WM_IME_STARTCOMPOSITION || msg == WM_IME_ENDCOMPOSITION)
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        // Win32 的按键、滚轮消息连续排列，不含 WM_MOUSEMOVE；保留 Alt+F4。
        if ((msg >= WM_LBUTTONDOWN && msg <= WM_MOUSEHWHEEL) || msg == WM_KEYDOWN || msg == WM_KEYUP
            || (msg == WM_SYSKEYDOWN && wParam != VK_F4) || msg == WM_SYSKEYUP || msg == WM_CHAR
            || msg == WM_SYSCHAR || msg == WM_UNICHAR) return 0;
    }
    return CallWindowProcW(gOriginalWndProc, hwnd, msg, wParam, lParam);
}

bool attachWindow(IDXGISwapChain* swapChain) {
    if (gWindow) return true;
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swapChain->GetDesc(&desc)) || !IsWindow(desc.OutputWindow)) return false;
    HWND hwnd = desc.OutputWindow;
    if (!ImGui::GetCurrentContext()) {
        ImGui::CreateContext();
        ImGuiIO& io    = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
    }
    if (!ImGui_ImplWin32_Init(hwnd)) return false;
    gOriginalWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&wndProcHook))
    );
    if (!gOriginalWndProc) {
        ImGui_ImplWin32_Shutdown();
        return false;
    }
    gWindow = hwnd;
    log::info("overlay: attached to game window {:p}", static_cast<void*>(hwnd));
    return true;
}

void closeGraphics() {
    requestIme(false);
    {
        std::lock_guard lock(gMessageMutex);
        gMessages.clear();
    }
    // 资源重载可能重建设备，只有图形引用全部放掉后才能通知主线程。
    gReleasePending = !graphics::release();
    if (!gReleasePending) ui::graphicsReleased();
}

bool draw(IDXGISwapChain* swapChain) {
    auto const state = graphics::prepare(swapChain);
    if (state != graphics::Result::Ready) return state == graphics::Result::Waiting;
    RECT rc{};
    if (!GetClientRect(gWindow, &rc)) return false;
    float const width  = float(rc.right - rc.left);
    float const height = float(rc.bottom - rc.top);
    if (width <= 0 || height <= 0) return true;
    if (!graphics::begin(ui::prepareFrame(width, height))) return false;
    startInput();
    drainMessages();
    pollMouseButtons();
    reportWindowChain();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    ui::drawFrame();
    ImGui::Render();
    requestIme(ImGui::GetIO().WantTextInput);
    if (!graphics::submit(width, height)) return false;
    menumetrics::submitted();
    return true;
}

void renderFrame(IDXGISwapChain* swapChain) {
    std::lock_guard lock(gRenderMutex);
    bool const attached = attachWindow(swapChain);
    if (!ui::wantsFrame()) {
        gFreshInput = true;
        return closeGraphics();
    }
    if (attached && !gReleasePending && draw(swapChain)) return;
    log::error("菜单：图形后端初始化或绘制失败，停止捕获输入并请求回退");
    ui::graphicsFailed();
    closeGraphics();
}

HRESULT STDMETHODCALLTYPE presentHook(IDXGISwapChain* swapChain, UINT sync, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST)) renderFrame(swapChain);
    return oPresent(swapChain, sync, flags);
}

HRESULT STDMETHODCALLTYPE present1Hook(IDXGISwapChain1* swapChain, UINT sync, UINT flags,
                                       DXGI_PRESENT_PARAMETERS const* params) {
    if (!(flags & DXGI_PRESENT_TEST)) renderFrame(swapChain);
    return oPresent1(swapChain, sync, flags, params);
}

HRESULT STDMETHODCALLTYPE resizeBuffersHook(IDXGISwapChain* swapChain, UINT count, UINT w, UINT h, DXGI_FORMAT fmt,
                                            UINT flags) {
    beforeResize();
    return oResizeBuffers(swapChain, count, w, h, fmt, flags);
}

HRESULT STDMETHODCALLTYPE resizeBuffers1Hook(IDXGISwapChain3* swapChain, UINT count, UINT w, UINT h, DXGI_FORMAT fmt,
                                             UINT flags, UINT const* mask, IUnknown* const* queues) {
    beforeResize();
    return oResizeBuffers1(swapChain, count, w, h, fmt, flags, mask, queues);
}

void STDMETHODCALLTYPE executeCommandListsHook(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) {
    if (ui::wantsFrame()) {
        std::unique_lock lock(gRenderMutex, std::try_to_lock);
        if (lock && ui::wantsFrame()) graphics::capture(queue);
    }
    oExecuteCommandLists(queue, count, lists);
}

BOOL WINAPI setCursorPosHook(int x, int y) {
    if (ui::blocksGameInput()) return TRUE;
    return oSetCursorPos(x, y);
}

BOOL WINAPI clipCursorHook(RECT const* rect) {
    if (ui::blocksGameInput()) return oClipCursor(nullptr);
    return oClipCursor(rect);
}

bool hook(void* target, void* detour, void** original) {
    if (!target) return false;
    if (!llHook(target, detour, original)) return false;
    gHookTargets.emplace_back(target, detour);
    return true;
}

LRESULT CALLBACK dummyProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

bool hookGraphics(HWND dummy) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory4>      factory;
    ComPtr<ID3D12Device>       device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain1>    swapChain;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) return false;
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) return false;
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width       = 64;
    sd.Height      = 64;
    sd.Format      = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc  = {1, 0};
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(factory->CreateSwapChainForHwnd(queue.Get(), dummy, &sd, nullptr, nullptr, &swapChain))) return false;

    void** scVtable    = *reinterpret_cast<void***>(swapChain.Get());
    void** queueVtable = *reinterpret_cast<void***>(queue.Get());
    log::info("overlay: Present at {:p}, Present1 at {:p}", scVtable[kPresentIndex], scVtable[kPresent1Index]);
    bool const ok = hook(scVtable[kPresentIndex], reinterpret_cast<void*>(&presentHook), reinterpret_cast<void**>(&oPresent))
        && hook(scVtable[kResizeBuffersIndex], reinterpret_cast<void*>(&resizeBuffersHook),
                reinterpret_cast<void**>(&oResizeBuffers));
    hook(scVtable[kPresent1Index], reinterpret_cast<void*>(&present1Hook), reinterpret_cast<void**>(&oPresent1));
    hook(scVtable[kResizeBuffers1Index], reinterpret_cast<void*>(&resizeBuffers1Hook),
         reinterpret_cast<void**>(&oResizeBuffers1));
    hook(queueVtable[kExecuteCommandListsIndex], reinterpret_cast<void*>(&executeCommandListsHook),
         reinterpret_cast<void**>(&oExecuteCommandLists));
    return ok;
}

} // namespace

bool install() {
    if (gInstalled) return true;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc   = dummyProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TesseraOverlayDummy";
    RegisterClassExW(&wc);
    HWND dummy = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr,
                                 wc.hInstance, nullptr);
    if (!dummy) return false;
    bool const ok = hookGraphics(dummy);
    DestroyWindow(dummy);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    if (!ok) {
        for (auto const& [target, detour] : gHookTargets) llUnhook(target, detour);
        gHookTargets.clear();
        log::error("overlay: could not hook DXGI Present");
        return false;
    }
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    hook(reinterpret_cast<void*>(GetProcAddress(user32, "SetCursorPos")), reinterpret_cast<void*>(&setCursorPosHook),
         reinterpret_cast<void**>(&oSetCursorPos));
    hook(reinterpret_cast<void*>(GetProcAddress(user32, "ClipCursor")), reinterpret_cast<void*>(&clipCursorHook),
         reinterpret_cast<void**>(&oClipCursor));
    if (!installInputGuard()) log::warn("overlay: the camera is not locked while the window is open");
    gInstalled = true;
    log::info("overlay: DXGI hooks installed");
    return true;
}

void uninstall() {
    if (!gInstalled) return;
    for (auto const& [t, d] : gHookTargets) llUnhook(t, d);
    gHookTargets.clear();
    uninstallInputGuard();
    std::lock_guard lock(gRenderMutex);
    if (gWindow && gOriginalWndProc) {
        SetWindowLongPtrW(gWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(gOriginalWndProc));
        ImGui_ImplWin32_Shutdown();
        gWindow = nullptr;
        gOriginalWndProc = nullptr;
    }
    gReleasePending = !graphics::release(true);
    gInstalled = false;
}

HWND gameWindow() { return gWindow; }
bool installed() { return gInstalled; }

} // namespace tessera::ui::overlay
