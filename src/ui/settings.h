// settings.h - the one mutable Config, plus the keyboard that edits it.
//
// Everything above the drawing code used to read a `const Config`, which meant
// "changing the size" was a recompile. The config now lives here, is written by
// settingsTick() and read by the drawing code, and both run on the same thread
// (the ImGui::Render detour), so there is nothing to synchronise.
//
// The game thread never reads this, which is why a torn value cannot happen and
// why there is no atomics noise around a handful of floats.
#pragma once

#include "ui/config.h"

namespace sn2mm {

// The live configuration. Callers must not cache a reference across frames in a
// way that assumes it is constant - it is not.
Config& settings();

// Loads sn2minimap.json over the built-in defaults, creating the file on first
// run. Call once at startup, after the log is open (the file path and every
// diagnostic go through it). Returns false when the file could not be used,
// which is not fatal: `settings()` is left holding usable values either way.
bool settingsInit();

// Reads the keyboard once per frame and applies the overlay's own bindings:
//
//   M          show / hide the whole overlay
//   N          cycle the zoom stops (kZoomStopsMetres)
//
// Must be called from the render detour, before minimapDraw(), on the same
// thread. Reads the game's window focus, so keys typed into another application
// do not reach the overlay.
//
// Deliberately no mouse wheel. The two obvious routes are both worse than they
// look: ImGuiIO carries MouseWheel but only DisplaySize has a layout we can
// justify relying on, and reading a version-dependent offset tens of bytes into
// that struct would be a crash waiting for the next game patch; a WH_MOUSE_LL
// hook would work but installs a process-wide global input hook, which is
// exactly the shape anti-cheat heuristics look for. N is one keypress either
// way, and it works.
void settingsTick();

}  // namespace sn2mm
