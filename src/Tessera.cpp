// Tessera - block-state dependent textures for Minecraft Bedrock (LeviLamina client mod).
#include "game/Engine.h"

#include "ll/api/mod/NativeMod.h"
#include "ll/api/mod/RegisterHelper.h"

#include <windows.h>

namespace tessera {

class TesseraMod {
public:
    static TesseraMod& getInstance() {
        static TesseraMod instance;
        return instance;
    }

    TesseraMod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }

    // Hooks go in load(): BlockGraphics::initBlocks runs during game start-up.
    bool load() {
        if (game::install(mSelf.getLogger(), mSelf.getDataDir())) return true;
        // LeviLamina lets go of a mod that does not load, and the game ended when the file left the memory.
        HMODULE self{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&getInstance), &self);
        return false;
    }
    bool enable() {
        game::resume();
        return true;
    }
    bool disable() {
        game::pause();
        return true;
    }
    bool unload() {
        game::uninstall();
        return true;
    }

private:
    ll::mod::NativeMod& mSelf;
};

} // namespace tessera

LL_REGISTER_MOD(tessera::TesseraMod, tessera::TesseraMod::getInstance());
