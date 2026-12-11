// symbols.h - resolve game addresses through the loader first, offsets.h second.
//
// Every pointer this mod needs used to be `moduleBase + rva::SOMETHING`, with
// the RVA baked in from the PDB of one specific build. That works until the
// game is patched: a stale RVA does not fail, it produces a plausible-looking
// address inside the image and the first call through it jumps into whatever
// function happens to live there now.
//
// The loader already carries a symbol table for the same build (it needs one to
// install its own hooks) and exposes it as `resolve_symbol`. Asking it first
// means a game update is a one-line change in the loader's table instead of
// three copies of offsets.h drifting apart. It also validates the value against
// the image size, so a symbol past the end of the module is refused rather than
// returned.
//
// What it cannot cover is the handful of RVAs we use that the loader has no
// business knowing - the ImGui text metric, FName's internals, the landscape
// query. Those still come from offsets.h, and the startup line says how many so
// a stale table is visible in the log instead of inferred from a crash.
#pragma once

#include <cstdint>

namespace sn2mm {

// The loader's resolve_symbol, or nullptr before start() hands it over.
void symbolsSetLoader(void* (*resolveSymbol)(const char* name));

// Address of `loaderName`, or `moduleBase + rva` when the loader does not know
// that name. Returns nullptr when the fallback address would be zero, which
// only happens with an unreadable module base.
void* symbolAddress(uintptr_t moduleBase, uintptr_t rva, const char* loaderName);

// How the resolutions went, for one line in the log at startup.
struct SymbolStats {
    int fromLoader = 0;   // the loader knew the name, and its value was usable
    int localOnly = 0;    // the loader had no such name; offsets.h answered
    int mismatched = 0;   // both had an answer, and they disagreed
    int unresolved = 0;   // neither produced a usable address
};

SymbolStats symbolsStats();
void symbolsResetStats();

}  // namespace sn2mm
