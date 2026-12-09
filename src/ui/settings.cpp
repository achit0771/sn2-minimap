#include "ui/settings.h"

#include <windows.h>

#include "ui/configfile.h"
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

void settingsTick() {
    // Reload first: a frame that both reloads and processes keys should act on
    // the values the player just saved, not the ones from the previous file.
    configFileTick(&g_config);

    // A minimap that reacts to keys typed into a background window is worse
    // than one that ignores keys entirely, so the focus test comes first.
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
}

}  // namespace sn2mm
