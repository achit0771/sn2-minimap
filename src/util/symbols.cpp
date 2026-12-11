#include "util/symbols.h"

#include "util/log.h"

#include <cstdint>

namespace sn2mm {

namespace {

using ResolveFn = void* (*)(const char*);

ResolveFn g_resolve = nullptr;

SymbolStats g_stats{};

}  // namespace

void symbolsSetLoader(ResolveFn resolveSymbol) {
    g_resolve = resolveSymbol;
}

void* symbolAddress(uintptr_t moduleBase, uintptr_t rva, const char* loaderName) {
    const uintptr_t fallback = moduleBase + rva;

    if (g_resolve != nullptr && loaderName != nullptr) {
        void* resolved = g_resolve(loaderName);
        if (resolved != nullptr) {
            // The loader validates its own table against the image size, so a
            // non-null answer is already known to be inside the module. What it
            // cannot know is that our offsets.h agrees - and when the two
            // disagree, exactly one of them was built from a different game
            // build. The loader's table is the one that also drives its hooks,
            // so a disagreement means the game moved and our copy is the stale
            // one: take the loader's value and say so loudly, once per name.
            if (fallback != 0 && reinterpret_cast<uintptr_t>(resolved) != fallback) {
                ++g_stats.mismatched;
                SN2MM_WARN("symbol %s: loader 0x%llX != offsets.h 0x%llX; using the loader "
                           "(offsets.h is stale for this build)",
                           loaderName, static_cast<unsigned long long>(
                                            reinterpret_cast<uintptr_t>(resolved)),
                           static_cast<unsigned long long>(fallback));
            } else {
                ++g_stats.fromLoader;
            }
            return resolved;
        }
        ++g_stats.localOnly;
    } else {
        ++g_stats.localOnly;
    }

    if (fallback == 0) {
        ++g_stats.unresolved;
        return nullptr;
    }
    return reinterpret_cast<void*>(fallback);
}

SymbolStats symbolsStats() {
    return g_stats;
}

void symbolsResetStats() {
    g_stats = SymbolStats{};
}

}  // namespace sn2mm
