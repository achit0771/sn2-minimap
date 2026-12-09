// dllmain.cpp - process attach, startup sequence, shutdown.
//
// The DLL is loaded as a proxy for tbs.dll, so DllMain runs under the loader
// lock and must do almost nothing: spawn a worker thread and return. Everything
// that touches files, MinHook or the game happens on that thread.

#include <windows.h>

#include <atomic>

#include "game/game.h"
#include "game/markers.h"
#include "hooks.h"
#include "render/draw.h"
#include "util/log.h"

namespace {

std::atomic<bool> g_stopRequested{false};
HMODULE g_module = nullptr;

uintptr_t moduleBase() {
    // The executable, not our DLL: every RVA in offsets.h is relative to it.
    return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
}

// Every RVA in offsets.h is meaningless outside the game executable. Reading
// base + rva against any other host walks into unmapped memory and takes the
// whole process down, so verify the host before touching a single address.
bool hostIsGame() {
    wchar_t path[MAX_PATH] = {0};
    const DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len == 0) {
        return false;
    }
    const wchar_t* name = path;
    for (DWORD i = 0; i < len; ++i) {
        if (path[i] == L'\\' || path[i] == L'/') {
            name = path + i + 1;
        }
    }
    return _wcsicmp(name, L"Subnautica2-Win64-Test.exe") == 0;
}

DWORD WINAPI workerThread(LPVOID) {
    sn2mm::logOpen();
    SN2MM_INFO("=== SN2 Minimap starting ===");

    // Refuse to run anywhere but the game. This is what makes the DLL safe to
    // load into a test harness, and it turns "wrong host" into a log line
    // instead of an access violation.
    if (!hostIsGame()) {
        SN2MM_INFO("host is not the game executable; mod stays idle");
        return 0;
    }

    SN2MM_INFO("module base = %p", reinterpret_cast<void*>(moduleBase()));

    static sn2mm::Painter painter;
    static sn2mm::GameReader reader;
    static sn2mm::MarkerScanner markers;

    if (!painter.init(moduleBase())) {
        SN2MM_ERROR("painter init failed; mod stays idle");
        return 0;
    }
    if (!reader.init(moduleBase())) {
        SN2MM_ERROR("game reader init failed; mod stays idle");
        return 0;
    }
    if (!markers.init(moduleBase())) {
        // Not fatal: the disc, the readout and the north marker all work
        // without the marker layer, and a partially resolved marker table is
        // exactly what a future game patch would produce. Say so and carry on.
        SN2MM_WARN("marker scanner init failed; markers disabled, disc still drawn");
    }

    // The engine is created a few frames after our thread starts, so retry the
    // hook install until it succeeds or we run out of patience.
    for (int attempt = 1; attempt <= 60 && !g_stopRequested.load(); ++attempt) {
        if (sn2mm::hooksInstall(moduleBase(), &painter, &reader, &markers)) {
            SN2MM_INFO("startup complete on attempt %d", attempt);
            return 0;
        }
        Sleep(500);
    }

    SN2MM_ERROR("gave up installing hooks after 60 attempts");
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        // Loader lock is held here: no file IO, no MinHook, no thread joins.
        CreateThread(nullptr, 0, workerThread, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        // Still under the loader lock. Make the detours inert and let process
        // teardown reclaim everything; uninstalling MinHook here would suspend
        // every thread and deadlock.
        g_stopRequested.store(true);
        sn2mm::hooksDisable();
    }
    return TRUE;
}
