// Tessera - keeps mouse look and clicks from the game while the pack screen is open.
// Apart from Overlay.cpp: the game headers clash with the system D3D12 header (so LeviLamina's
// hook for the overlay lives here too).
#include "ui/UiCommon.h"

#include "ll/api/memory/Hook.h"
#include "mc/deps/input/MouseDevice.h"

namespace tessera::ui {
bool blocksGameInput();
}

namespace tessera::ui::overlay {
namespace {

// Bedrock reads mouse look and clicks through MouseDevice::feed (raw deltas the window message
// filter cannot stop): dropped while the window holds the input. The one thing let through is the
// release of a button the game saw go down (the click that opened the window): without it the
// game takes that button for held, and its next click does nothing.
// Buttons (bit n: button n) the game has seen go down and not come up. All of them at first: the
// click that opens the window for the first time went down before this hook was there.
unsigned gGameHeld = ~0u;
LL_TYPE_INSTANCE_HOOK(
    MouseFeedHook, ll::memory::HookPriority::Highest, MouseDevice, &MouseDevice::feed, void, char button, schar data,
    short x, short y, short dx, short dy, bool motionless
) {
    bool const     isButton = button > 0 && button < 7 && button != 4; // 0 and 7: movement, 4: the wheel
    unsigned const bit      = isButton ? 1u << button : 0u;
    if (ui::blocksGameInput() && !(isButton && data == 0 && (gGameHeld & bit))) return;
    if (isButton) gGameHeld = data ? gGameHeld | bit : gGameHeld & ~bit;
    origin(button, data, x, y, dx, dy, motionless);
}

bool gHooked = false;

} // namespace

bool llHook(void* target, void* detour, void** original) {
    return ll::memory::hook(target, detour, original, ll::memory::HookPriority::Normal) == 0;
}
void llUnhook(void* target, void* detour) { ll::memory::unhook(target, detour); }

bool installInputGuard() {
    if (gHooked) return true;
    gGameHeld = ~0u;
    gHooked   = MouseFeedHook::hook() == 0;
    return gHooked;
}

void uninstallInputGuard() {
    if (gHooked) MouseFeedHook::unhook();
    gHooked = false;
}

} // namespace tessera::ui::overlay
