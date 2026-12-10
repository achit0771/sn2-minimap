#include "ui/settings.h"

#include <windows.h>

#include <cmath>

#include "ui/configfile.h"
#include "ui/minimap.h"
#include "util/log.h"

namespace sn2mm {

namespace {

Config g_config;

// True when a window of this process owns the foreground. Without this the
// overlay would toggle whenever the player pressed M in Discord, which is both
// surprising and, in a game where M is not bound, looks like a mod bug.
bool gameIsForeground() {
    const HWND fg = GetForegroundWindow();
    if (fg == nullptr) {
        return false;
    }
    DWORD owner = 0;
    GetWindowThreadProcessId(fg, &owner);
    return owner == GetCurrentProcessId();
}

// Edge-triggered press. GetAsyncKeyState's low bit is documented as "pressed
// since the previous call", which is exactly the semantics wanted here and
// costs no state of our own. Nothing else in this DLL polls these keys, so
// there is no consumer to steal the bit from.
bool pressedOnce(int vk) {
    return (GetAsyncKeyState(vk) & 0x0001) != 0;
}

void stepZoom(int delta) {
    const int stop = cycleZoomStop(g_config.zoomStop, delta);
    if (stop == g_config.zoomStop) {
        return;
    }
    g_config.zoomStop = stop;
    SN2MM_INFO("zoom -> %.0f m per radius", static_cast<double>(g_config.rangeMetres()));
}

// Wheel -> zoom.
//
// ImGui reports one notch as 1.0, but a precision touchpad sends fractions and
// some mice send 120-per-notch integers that arrive here as a large float, so
// the delta is accumulated and spent in whole stops. Spending 0.4 of a notch
// now would otherwise be dropped, and the player would have to spin the wheel
// twice for one click.
//
// Sign: positive is "wheel up", which every map in the genre treats as zoom in -
// i.e. a smaller radius, hence the negative delta.
void applyWheelZoom(float wheel) {
    static float pending = 0.0f;
    if (!std::isfinite(wheel)) {
        pending = 0.0f;
        return;
    }
    pending += wheel;

    while (pending >= 1.0f) {
        pending -= 1.0f;
        stepZoom(-1);
    }
    while (pending <= -1.0f) {
        pending += 1.0f;
        stepZoom(1);
    }
}

}  // namespace

Config& settings() { return g_config; }

bool settingsInit() {
    // Snapshot the built-in defaults before they are overwritten by the file:
    // configFileInit() needs the defaults to fall back to and to write the
    // template from, and g_config is about to become the thing it writes into.
    const Config defaults;
    const bool ok = configFileInit(defaults, &g_config);
    SN2MM_INFO("settings file: %ls", configFilePath());
    return ok;
}

void settingsTick(const PointerState& pointer) {
    // Reload first: a frame that both reloads and processes input should act on
    // the values the player just saved, not the ones from the previous file.
    configFileTick(&g_config);

    // A minimap that reacts to input typed into a background window is worse
    // than one that ignores input entirely, so the focus test comes first.
    if (!gameIsForeground()) {
        return;
    }

    if (pressedOnce('M')) {
        g_config.visible = !g_config.visible;
        SN2MM_INFO("overlay %s", g_config.visible ? "shown" : "hidden");
    }

    if (pressedOnce('N')) {
        stepZoom(1);
    }

    // The wheel belongs to the overlay only while it is on screen and the game's
    // own UI is not asking for the mouse. Otherwise scrolling a game menu (or
    // zoom-ing the sub's camera, whatever the game binds the wheel to) would
    // silently rewrite the minimap's range.
    if (g_config.visible && !pointer.captured) {
        applyWheelZoom(pointer.wheel);
    }
}

void settingsMapClick(const Painter& painter, const PlayerState& player,
                      const PointerState& pointer) {
    // Only a left click on the disc while the map is up. The rest of the screen
    // belongs to the game, which is why this returns silently rather than
    // logging anything for a miss.
    if (!pointer.pressed[0] || !pointer.valid || !g_config.visible || !player.valid) {
        return;
    }

    double dx = 0.0;
    double dy = 0.0;
    if (!minimapScreenToWorld(painter, g_config, pointer.x, pointer.y, player.heading, &dx, &dy)) {
        return;
    }

    // Logged in both spaces on purpose. The offset from the player proves the
    // inverse rotation, and the world position is what the next step will use -
    // a mirrored answer looks fine in one and obviously wrong in the other.
    //
    // The location is in centimetres and the offset is in metres, so the two
    // are converted to one unit before being added; mixing them printed a world
    // position a hundred times too far out, which looked like a scale error in
    // the projection rather than a units error in the log.
    const double worldX = player.location.X / 100.0 + dx;
    const double worldY = player.location.Y / 100.0 + dy;
    SN2MM_INFO("map click: screen (%.0f, %.0f) -> offset (%.1f, %.1f) m -> world (%.1f, %.1f)",
               static_cast<double>(pointer.x), static_cast<double>(pointer.y), dx, dy, worldX,
               worldY);
}

}  // namespace sn2mm
