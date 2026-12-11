// mousehook.h - the mouse, observed rather than owned.
//
// Why this exists at all, in one paragraph. While the mod was a proxy DLL it
// owned d3d11 Present and the ImGui backend, so the backend's WndProc fed
// ImGuiIO every frame: MousePos, MouseDown and MouseWheel were all live. As a
// SN2Loader plugin it owns neither. The loader installs its own WndProc for its
// console, and that proc handles WM_KEYDOWN and nothing else - no mouse, no
// wheel. Its own copy of ImGuiIOHead stops at DisplaySize, and it never calls
// AddMousePosEvent or AddMouseWheelEvent. Measured consequence in the running
// game: ImGuiIO::MousePos sits at its initialised -FLT_MAX forever, and
// MouseWheel stays exactly 0.000 for the whole session, so the wheel did nothing
// and clicks never registered.
//
// The first fix subclassed the game window to see the messages directly. It
// crashed the game on the first frame: SN2Loader re-checks GWLP_WNDPROC every
// frame and re-attaches whenever it does not find its own proc, so our proc and
// its proc ended up chained to each other and every message recursed until the
// stack overflowed. The UE log kept the evidence - alternating USER32 /
// dwmapi (the loader's host name) / sn2-minimap frames.
//
// So the mouse is observed, not owned: a WH_MOUSE_LL hook on its own thread with
// its own message pump. It changes nothing the game or the loader sees, and it
// cannot be detached by the engine recreating its window.
//
// Threading: the hook proc runs on the hook thread and only stores atomics; the
// drawing code drains them on the render thread. Nothing here blocks.
#pragma once

#include <cstdint>

namespace sn2mm {

// What the mouse did between two polls.
struct MouseSample {
    // Position in client pixels, from the OS cursor - the same space as the draw
    // list. Good only when `overGame` is set.
    float x = 0.0f;
    float y = 0.0f;
    // Level state, 0 = left, 1 = right, 2 = middle.
    bool down[3] = {false, false, false};
    // Rising edge since the previous poll. Unlike a level sampler this cannot
    // miss a click that went down and up between two frames.
    bool pressed[3] = {false, false, false};
    // Wheel movement in ImGui's units (one notch is 1.0), drained by the poll:
    // reading it twice returns 0.0 the second time.
    float wheel = 0.0f;
    // True only when the cursor is over the game window and that window has
    // focus, i.e. a click here is really aimed at the game.
    bool overGame = false;
};

// Starts the hook thread, if it is not already running. Safe to call every
// frame; it does nothing once the hook is up, and retries when an earlier
// attempt failed.
void mouseHookEnsure();

// Drains the accumulated state into `out` and starts a new interval. Call once
// per frame from the render thread, before the drawing code reads the pointer.
void mouseHookPoll(MouseSample* out);

// Stops the hook thread and clears the accumulated state. For tests and unload.
void mouseHookDetach();

// Marks a circle in client pixels that the hook should swallow mouse events in,
// so that clicking or dragging on the map does not also turn the camera. The
// game looks around on a left-button drag, and the map sits on top of exactly
// the pixels a player is most likely to drag across.
//
// Swallowing happens in the hook proc, i.e. before the game's own input code
// sees the message - the mod never gets a chance to cancel it later. The
// triangle of cost: events over the disc stop reaching the game entirely, so
// this is published only while the map is actually drawn, and only for the
// game window being in the foreground.
//
// `hudDragging` is deliberately not part of this: a click that starts inside
// the disc is swallowed on press *and* release, so the game never sees a
// half-drag that began on the map and ended somewhere else.
void mouseHookSetConsumeDisc(bool active, float cx, float cy, float radius);

// True while a button pressed inside the disc is still held, i.e. exactly the
// window in which the game must not read camera-look input. The hook swallows
// the messages, but swallowing arrives too late for look input (raw input is
// delivered first), so the caller uses this to gate the camera through the
// engine instead. Cleared on release, on button-up lost focus, and whenever the
// disc is unpublished, so a stuck value cannot leave the camera dead.
bool mouseHookDiscDragActive();

// Diagnostics for the gate's own inputs, because the three ways it can fail
// look identical from outside: the disc was never published, the press was never
// swallowed, or the swallow happened and the engine ignored the gate anyway.
// Read from the game thread each tick and logged on change.
uint32_t mouseHookSwallowedPresses();
bool mouseHookConsumeDiscPublished();


}  // namespace sn2mm
