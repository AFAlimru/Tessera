// Tessera - Java mob models and motion (OptiFine CEM) from Tessera's pack folder, in game.
//
// They are made into Bedrock's files (core/entity/Cem) in a resource pack of Tessera's own,
// mods/Tessera/resource_packs/TesseraMobs, which LeviLamina puts in the game's pack stack when it
// starts. The pack is always there, empty without such packs, so switching one on or off only
// takes a reload (F3+R): the game is made to list the pack's files again then.
#pragma once

#include <filesystem>

namespace ll::io {
class Logger;
}

class ResourcePackManager;

namespace tessera::game::entities {

// The game's own resource packs: data/resource_packs, beside its program.
std::filesystem::path gamePacks();

// Call in load(), after folderpacks::init and before the game looks for packs.
void init(ll::io::Logger& logger, std::filesystem::path const& modDir);
// Makes the files again when the packs' mob files changed. Main thread, after
// folderpacks::refresh() and before the game reads its packs (null: it has not found them yet).
void update(ResourcePackManager* packs = nullptr);

} // namespace tessera::game::entities
