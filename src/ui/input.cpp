#include "ui/input.h"

#include <windows.h>

#include <cmath>
#include <cstddef>

#include "render/imgui_abi.h"
#include "ui/gamewindow.h"
#include "ui/mousehook.h"
#include "util/log.h"

namespace sn2mm {

namespace {

PointerState g_state;
PointerCheck g_check;

// Cursor position in client pixels, from the OS.
//
// Only pointerVerify uses this now; the pointer state itself comes from
// ui/mousehook.cpp, which subclasses the game window. GetCursorPos remains the
// independent second opinion that makes the verification worth anything.
bool cursorInClient(HWND hwnd, float* x, float* y) {
    POINT p{};
    if (!GetCursorPos(&p)) {
        return false;
    }
    if (!ScreenToClient(hwnd, &p)) {
        return false;
    }
    *x = static_cast<float>(p.x);
    *y = static_cast<float>(p.y);
    return true;
}

}  // namespace

bool pointerSample(void* io, const PointerState** out) {
    (void)io;
    if (out == nullptr) {
        return false;
    }

    const HWND hwnd = gameWindow();
    if (hwnd == nullptr) {
        g_state = PointerState{};
        *out = &g_state;
        return false;
    }

    // Buttons, wheel and position all come from the message pump now.
    //
    // They used to come from ImGuiIO, and that was wrong in a way the game
    // log proved: the loader feeds ImGui no mouse at all (no AddMousePosEvent,
    // no AddMouseWheelEvent, and its WndProc handles only keys), so MousePos sat
    // at -FLT_MAX and MouseWheel stayed 0.000 for entire sessions. See
    // ui/mousehook.h for the measurement and the replacement.
    mouseHookEnsure();
    MouseSample sample;
    mouseHookPoll(&sample);

    for (int i = 0; i < 3; ++i) {
        g_state.down[i] = sample.down[i];
        g_state.pressed[i] = sample.pressed[i];
    }
    g_state.wheel = sample.wheel;
    // ImGui would set this when one of its own windows is hovered. This mod
    // draws no ImGui windows - the disc is raw vertices on the foreground draw
    // list - so nothing can claim the mouse and the map always owns it.
    g_state.captured = false;

    g_state.x = sample.x;
    g_state.y = sample.y;
    g_state.valid = sample.overGame;

    // One line at startup pinning down which coordinate space things are in.
    // DisplaySize is the framebuffer (3840x2160 while the client is 2560x1600 at
    // 150%), the draw list is in client pixels, and the cursor is converted into
    // client pixels - so the disc, the mouse and the screenshot agree.
    static bool loggedSpace = false;
    if (!loggedSpace) {
        loggedSpace = true;
        RECT client{};
        const bool sized = GetClientRect(hwnd, &client) != 0;
        const auto* imgui = static_cast<const ImGuiIO*>(io);
        SN2MM_INFO("pointer space: DisplaySize %.0fx%.0f, client %ldx%ld, cursor (%.1f, %.1f),"
                   " imgui MousePos (%.1f, %.1f)",
                   imgui != nullptr ? static_cast<double>(imgui->DisplaySize.x) : 0.0,
                   imgui != nullptr ? static_cast<double>(imgui->DisplaySize.y) : 0.0,
                   sized ? client.right - client.left : 0L, sized ? client.bottom - client.top : 0L,
                   static_cast<double>(sample.x), static_cast<double>(sample.y),
                   imgui != nullptr ? static_cast<double>(imgui->MousePos.x) : 0.0,
                   imgui != nullptr ? static_cast<double>(imgui->MousePos.y) : 0.0);
    }

    *out = &g_state;
    return g_state.valid;
}

void pointerVerify() {
    const HWND hwnd = gameWindow();
    if (hwnd == nullptr) {
        return;
    }

    float cx = 0.0f;
    float cy = 0.0f;
    if (!cursorInClient(hwnd, &cx, &cy)) {
        return;
    }

    g_check.osX = cx;
    g_check.osY = cy;
    g_check.haveCursor = true;
    ++g_check.samples;

    // What this check can still prove: the cursor really is in the same space as
    // the draw list. The draw list measures client pixels, so a cursor mapped
    // through ScreenToClient must land inside [0, clientW) x [0, clientH).
    float w = 0.0f;
    float h = 0.0f;
    const bool sized = gameClientSize(&w, &h);
    const bool inside = !sized || (cx >= -1.0f && cy >= -1.0f && cx <= w + 1.0f && cy <= h + 1.0f);
    g_check.ioX = cx;
    g_check.ioY = cy;
    g_check.dx = 0.0f;
    g_check.dy = 0.0f;
    if (!inside) {
        ++g_check.mismatches;
    }

    const bool early = g_check.samples <= 3;
    const bool periodic = (g_check.samples % 900) == 0;
    if (!early && !periodic) {
        return;
    }
    if (inside) {
        SN2MM_INFO("pointer check: cursor (%.1f, %.1f) inside client (%.0fx%.0f) [%d/%d ok]",
                   static_cast<double>(cx), static_cast<double>(cy), static_cast<double>(w),
                   static_cast<double>(h), g_check.samples - g_check.mismatches, g_check.samples);
    } else {
        SN2MM_INFO("pointer check: cursor (%.1f, %.1f) OUTSIDE client (%.0fx%.0f) [%d/%d bad]",
                   static_cast<double>(cx), static_cast<double>(cy), static_cast<double>(w),
                   static_cast<double>(h), g_check.mismatches, g_check.samples);
    }
}

const PointerCheck& pointerCheck() { return g_check; }

}  // namespace sn2mm
