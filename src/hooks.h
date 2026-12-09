// hooks.h - MinHook installation and the per-frame callbacks.
//
// Two detours matter:
//
//   UWorld::Tick   runs on the game thread with the world pointer in hand.
//                  We capture it, read player state, then call through.
//   ImGui::NewFrame runs once per rendered frame. Drawing after the original
//                  returns is the only safe point: ImGui has started a frame,
//                  so GetForegroundDrawList() hands back a live draw list.
#pragma once

#include <cstdint>

namespace sn2mm {

class Painter;
class GameReader;
class MarkerScanner;

// Verifies the executable matches the build offsets.h was generated from, then
// installs both detours. Returns false (and logs why) on a build mismatch -
// hooking the wrong bytes freezes the engine instead of failing loudly.
bool hooksInstall(uintptr_t moduleBase, Painter* painter, GameReader* reader,
                  MarkerScanner* markers);

// Makes the detours inert. Safe to call from DllMain; does not uninstall
// MinHook, because MH_DisableHook suspends threads and would deadlock under
// the loader lock.
void hooksDisable();

bool hooksInstalled();

}  // namespace sn2mm
