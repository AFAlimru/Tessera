// 仅供 Overlay 的 Present / Resize 钩子使用；所有调用由同一渲染锁串行化。
#pragma once

#include "ui/Overlay.h"

#include <d3d12.h>
#include <dxgi1_4.h>

namespace tessera::ui::overlay::graphics {

enum class Result { Ready, Waiting, Failed };

void capture(ID3D12CommandQueue* queue);
Result prepare(IDXGISwapChain* swapChain);
bool begin(bool fontsChanged);
bool submit(float width, float height);
bool dropBuffers(); // F11 / ResizeBuffers 可能在窗口线程，只解除交换链引用
bool release(bool uninstall = false);

} // namespace tessera::ui::overlay::graphics
