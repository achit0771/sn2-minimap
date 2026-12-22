// settings.h - the one mutable Config, plus the input that edits it.
//
// Everything above the drawing code used to read a `const Config`, which meant
// "changing the size" was a recompile. The config now lives here, is written by
// settingsTick() and read by the drawing code, and both run on the same thread
// (the ImGui::Render detour), so there is nothing to synchronise.
//
// The game thread reads a separate snapshot of the trail recording settings.
#pragma once

#include "game/game.h"
#include "render/draw.h"
#include "ui/config.h"
#include "ui/input.h"

namespace sn2mm {

// The live configuration. Callers must not cache a reference across frames in a
// way that assumes it is constant - it is not.
Config& settings();

struct TrailRecordingSettings {
    float minutes;
    float sampleMetres;
};

// The game thread receives both values from the same configuration update.
TrailRecordingSettings trailRecordingSettings();

// Loads sn2minimap.json over the built-in defaults, creating the file on first
// run. Call once at startup, after the log is open (the file path and every
// diagnostic go through it). Returns false when the file could not be used,
// which is not fatal: `settings()` is left holding usable values either way.
bool settingsInit();

// Reads the keyboard and the pointer once per frame and applies the overlay's
// own bindings:
//
//   M            show / hide the whole overlay
//   N            cycle the zoom stops (kZoomStopsMetres)
//   wheel        zoom in / out, one stop per notch
//
// Must be called from the render detour, after pointerSample(), before
// minimapDraw(), on the same thread. Reads the game's window focus, so keys
// typed into another application do not reach the overlay.
//
// The mouse used to be out of reach here, and the old comment in this file said
// why: reading a version-dependent offset into ImGuiIO was a crash waiting for
// the next patch. That reasoning no longer holds - the game ships a PDB, the
// offsets are dumped from it and pinned by static_assert in render/imgui_abi.h,
// and ui/input.cpp verifies the result against the OS cursor every frame instead
// of trusting it.
void settingsTick(const PointerState& pointer);

// Handles a click that landed on the disc: converts it from client pixels into
// an offset from the player, in metres, and reports it.
//
// Right now it only logs, and that is deliberate. The conversion is the part
// worth proving first - a mirrored or rotated inverse still produces a plausible
// looking number, so the log line is checked against a known landmark before
// anything is built on top of it. Panning, zooming and dropping a marker all
// hang off the same call.
//
// Called from the render thread, after the painter knows the frame's size, which
// is what makes the disc's centre and radius available here at all.
void settingsMapClick(const Painter& painter, const PlayerState& player, const PointerState& pointer);

}  // namespace sn2mm
