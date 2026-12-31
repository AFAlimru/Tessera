#pragma once
// Memory for the C libraries (stb, zlib), from where the rest of Tessera has it: operator new, which is the
// game's own allocator in the mod. Their default, malloc, is the system heap, whose lock is held while a
// large block is made or freed. Another mod installing a hook at that moment (the hook library freezes all
// threads, then needs that same heap) never came back: the game froze while loading, most of all with many
// packs on.

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>

namespace tessera::memory {

inline void* take(size_t size) { return ::operator new(size, std::nothrow); }

inline void give(void* block) { ::operator delete(block); }

inline void* resize(void* block, size_t from, size_t to) {
    void* const out = take(to);
    if (!out) return nullptr;
    if (block) std::memcpy(out, block, std::min(from, to));
    give(block);
    return out;
}

// zlib's: items * size bytes.
inline void* zTake(void*, unsigned items, unsigned size) { return take(size_t(items) * size); }

inline void zGive(void*, void* block) { give(block); }

} // namespace tessera::memory
