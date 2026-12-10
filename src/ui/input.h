// input.h - the pointer, as the drawing code wants to see it.
//
// Every field here now comes from ui/mousehook.cpp, which subclasses the game
// window and translates WM_MOUSEMOVE / WM_LBUTTONDOWN / WM_MOUSEWHEEL into this
// struct. That is a rewrite of the previous design, which read ImGuiIO on the
// theory that the loader's ImGui backend fed it. It does not: SN2Loader installs
// its own WndProc that handles keys only, never calls AddMousePosEvent or
// AddMouseWheelEvent, and its own ImGuiIOHead copy stops at DisplaySize. In the
// running game ImGuiIO::MousePos stayed at -FLT_MAX for the whole session and
// MouseWheel stayed 0.000, so the wheel zoom was dead code. See mousehook.h.
//
// The coordinate space is client pixels - same as the draw list - so hit-testing
// needs no ratio. pointerVerify checks that claim at runtime, out loud.
#pragma once

#include <cstdint>

namespace sn2mm {

struct PointerState {
    // Position in the same coordinate space as the draw list, i.e. client
    // pixels. Good only when `valid` is set.
    float x = 0.0f;
    float y = 0.0f;
    // 0 = left, 1 = right, 2 = middle.
    bool down[3] = {false, false, false};
    // Rising edge since the previous frame, derived in the WndProc from the
    // actual WM_*BUTTONDOWN messages - so unlike a level sampler it cannot miss
    // a click that went down and up between two frames.
    bool pressed[3] = {false, false, false};
    // Wheel movement since the previous frame, in ImGui's units (one notch is
    // 1.0). Drained on read: the WndProc accumulates WM_MOUSEWHEEL deltas and
    // the poll empties the accumulator, so a notch is seen exactly once.
    float wheel = 0.0f;
    // Reserved. The mod draws raw vertices rather than ImGui windows, so nothing
    // can claim this frame's mouse; it stays false and the map always owns it.
    bool captured = false;
    // True when the cursor is over this process's window and that window has
    // focus - i.e. a click here really is aimed at the game.
    bool valid = false;
};

// Reads the pointer for this frame. `io` is `Sn2DrawFn`'s second argument and is
// now used only to log ImGui's (dead) MousePos in the one startup diagnostic, so
// a null io is harmless. Returns whether `valid` is set this frame.
bool pointerSample(void* io, const PointerState** out);

// Confirms at runtime that the cursor converts into a point inside the client
// rect - i.e. that the mouse really is in the draw list's coordinate space.
// A unit test cannot check that; only the running game can. Call once per frame.
void pointerVerify();

struct PointerCheck {
    bool haveCursor = false;
    // Both fields hold the OS cursor in client pixels now; ioX/ioY keep their
    // names because the diagnostics line prints them positionally.
    float ioX = 0.0f;
    float ioY = 0.0f;
    float osX = 0.0f;
    float osY = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
    int samples = 0;
    int mismatches = 0;
};

// Latest verification result, for the diagnostics line.
const PointerCheck& pointerCheck();

}  // namespace sn2mm
