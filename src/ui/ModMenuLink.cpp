#include "ui/ModMenuLink.h"

#include "ui/PackScreen.h"
#include "ui/UiCommon.h"

#include "modmenu/ModMenuApi.h" // third_party/modmenu (MIT): a plain C ABI, looked up at runtime

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace tessera::ui::modmenulink {
namespace {

constexpr char const* kMod = "Tessera"; // the "name" of manifest.json
ModMenuApi const*     gApi   = nullptr;
int                   gTries = 0;

// ModMenuBE's "Config" button: it closes its own menu, then calls this (on the render thread);
// the window opens on the next main-thread frame.
void openScreen(void*) { packscreen::requestOpen(); }

} // namespace

void poll() {
    if (gApi || gTries > 600) return; // about ten seconds of frames, checked every 30
    if (gTries++ % 30 != 0) return;
    HMODULE const mm = GetModuleHandleW(L"ModMenuBE.dll");
    if (!mm) return;
    auto const get = reinterpret_cast<ModMenu_GetApiFn>(GetProcAddress(mm, "ModMenu_GetApi"));
    ModMenuApi const* api = get ? get(1) : nullptr;
    if (!api) return;
    if (!api->setExternalScreen(kMod, &openScreen, nullptr)) {
        log::warn("ModMenuBE: could not register Tessera's pack screen");
        gTries = 1000;
        return;
    }
    gApi = api;
    log::info("ModMenuBE: Tessera's \"Config\" button opens the pack screen");
}

bool openMenu() { return gApi && gApi->openMenu(nullptr, 0); }

void unregister() {
    if (gApi) gApi->unregister(kMod);
    gApi = nullptr;
}

} // namespace tessera::ui::modmenulink
