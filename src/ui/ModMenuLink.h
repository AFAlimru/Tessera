// Tessera - ModMenuBE support: Tessera's entry in ModMenuBE's mod list opens the pack screen.
#pragma once

namespace tessera::ui::modmenulink {

// Main thread, called every frame: registers with ModMenuBE once it is loaded (ModMenuBE is
// optional; nothing happens without it). Cheap after it succeeded or gave up.
void poll();
void unregister();

} // namespace tessera::ui::modmenulink
