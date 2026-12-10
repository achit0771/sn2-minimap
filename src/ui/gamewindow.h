// gamewindow.h - the window this process draws into.
//
// One definition, used by both the painter (which needs the size) and the mouse
// layer (which needs the origin to convert screen pixels into client pixels).
// It used to be duplicated, and the two copies disagreed with the loader's rule:
// "largest visible window of this process" picks up the helper console
// (237x39 at -32000,-32000) that the loader creates for its log.
//
// The rule below is the loader's (SN2Loader/src/overlay.cpp, find_window_proc):
// same pid, visible, client area at least 320x240, and a class name containing
// "Unreal" wins over a bigger non-Unreal window.
#pragma once

#include <windows.h>

namespace sn2mm {

// Cached; the cache is dropped when the handle dies, which is what happens when
// the player changes display mode and the game recreates its window.
HWND gameWindow();

// Forgets the cached handle. Only needed by tests.
void gameWindowForget();

// Client size in pixels. False when no window can be found.
bool gameClientSize(float* outW, float* outH);

}  // namespace sn2mm
