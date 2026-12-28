// Tessera - resource packs in Tessera's own folder (mods/Tessera/resourcepacks/).
//
// Bedrock packs (.mcpack, or a folder with manifest.json) whose Java-format files Tessera reads
// itself, without a place in the game's pack stack, and plain Java packs (a .zip or folder with
// assets/minecraft/, their pack.mcmeta overlays applied). This is the only place Java files are
// read from: the game's global packs are the game's. Which are on, and in what order, is kept in
// data/resourcepacks.json (the F3+P menu edits it; F3+R reloads).
#pragma once

#include "core/java/JavaPack.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ll::io {
class Logger;
}

namespace tessera::game::folderpacks {

// modDir: mods/Tessera (the folder holds resourcepacks/, the list goes to data/).
void init(ll::io::Logger& logger, std::filesystem::path const& modDir);

// The switched-on packs, top (highest priority) first, as one source.
class Stack {
public:
    bool empty() const { return mPacks.empty(); }
    // From the highest pack holding it.
    std::optional<std::string> read(std::string const& path) const;
    // Every pack's copy, highest first (same text once).
    std::vector<std::string> readAll(std::string const& path) const;
    // What each pack has there, highest first.
    std::vector<std::optional<std::string>> readEach(std::string const& path) const;
    // Every file whose path starts with prefix, in any pack (sorted, no duplicates).
    std::vector<std::string> list(std::string const& prefix) const;
    // What read(path) would give, as a stamp (java::Assets::stamp): 0 when no pack has it.
    std::optional<uint64_t> stamp(std::string const& path) const;
    std::vector<std::string> const& names() const { return mNames; }

private:
    friend std::shared_ptr<Stack const> current();
    std::vector<std::shared_ptr<java::Assets>> mPacks;
    std::vector<std::string>                   mNames;
};

// The switched-on packs, as the folder was at the last refresh(). Never null.
std::shared_ptr<Stack const> current();
// Look at the folder again on the next current(): the packs, the list, and each folder pack's
// files (opened zips are kept while their size and time stay the same). Main thread, when a
// reload starts.
void refresh();
// Counts refresh() calls: one per pack reload.
uint64_t generation();

// For the menu: every pack in the folder, the switched-on ones first in their order.
struct Entry {
    std::string name; // file or folder name
    bool        on = true;
};
std::vector<Entry> all();
// Saves the choice (on packs top first, then off packs).
bool save(std::vector<Entry> const& packs);

std::filesystem::path folder();

// The pack ids (header uuid, lower case) of the packs in the folder, switched on or not.
std::set<std::string> ids();

// Copies packs from elsewhere (the game's resource_packs) into the folder and switches them on,
// under the ones already on, in the order given. Any thread; takes as long as the files do.
struct Import {
    std::filesystem::path source;  // a pack folder, or a .mcpack / .zip
    std::string           name;    // shown in the log
    std::string           subpack; // the chosen subpack's folder: its Java files go over the pack's own
};
// For each pack, in the order given: was it copied, whole?
std::vector<bool> importPacks(std::vector<Import> const& packs);
// After a copy: takes the original away. False when some of it could not be deleted.
bool removeOriginal(std::filesystem::path const& source);
// Is there nothing in the pack but Java files (and its manifest, icon and texts about it)? Then
// the game itself has no use for it. A zip counts as having more.
bool onlyJavaFiles(std::filesystem::path const& source);

// Files and folders in the folder that are neither Bedrock packs (manifest.json) nor Java packs
// (assets/minecraft/): left out.
std::vector<std::string> skipped();

// A file of one pack in the folder (manifest.json, pack_icon.png...), switched on or not. A pack
// without a manifest.json is a plain Java pack.
std::optional<std::string> readFrom(std::string const& pack, std::string const& path);

} // namespace tessera::game::folderpacks
