// plugin.cpp - the SN2Loader entry point, and the only place that talks to it.
//
// This file replaces the old proxy + dllmain pair. The mod no longer hijacks a
// DLL slot of its own: the loader owns `dwmapi.dll`, owns the single MinHook
// instance in the process, and owns the ImGui::Render detour. A plugin that
// brought its own copy of any of those would fight the loader for them - two
// MinHook clients on one target do not chain, the second patch simply orphans
// the first detour.
//
// So the split is:
//
//   hooking      -> api->hook_install("UGameViewportClient::Tick", ...)
//   drawing      -> api->register_draw(callback)
//   logging      -> api->log, mirrored into our own file
//   everything else (ImGui draw-list calls, the object graph) -> ours, because
//   the SDK deliberately exposes only what is generic
//
// The body of the work is unchanged from the standalone build: the same
// GameReader samples the player, the same MarkerScanner walks the level, the
// same Painter draws. What is gone is the startup sequence and the two detours.

#include <windows.h>

#include <sn2/sn2.h>

#include <atomic>
#include <cstring>

#include "game/game.h"
#include "game/markers.h"
#include "game/terrain.h"
#include "offsets.h"
#include "render/draw.h"
#include "ui/input.h"
#include "ui/gamewindow.h"
#include "ui/minimap.h"
#include "ui/mousehook.h"
#include "ui/settings.h"
#include "util/log.h"

namespace sn2mm {

namespace {

const Sn2Api* g_api = nullptr;

// A private copy of the function table. The loader builds it once and never
// moves it, but copying means a future loader that hands out a stack copy (or
// reuses the buffer per plugin) cannot pull the table out from under a draw
// callback that runs 60 times a second.
Sn2Api g_apiCopy{};

Painter g_painter;
GameReader g_reader;
MarkerScanner g_markers;
TerrainSampler g_terrain;

std::atomic<bool> g_active{false};
std::atomic<uint64_t> g_tickCount{0};
std::atomic<uint64_t> g_frameCount{0};

using TickFn = void (*)(void* self, float deltaSeconds);

TickFn g_originalTick = nullptr;
void* g_tickTarget = nullptr;

uintptr_t moduleBase() {
    // The executable, not our DLL: every RVA in offsets.h is relative to it.
    return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
}

// Every RVA in offsets.h is meaningless outside the game executable. Reading
// base + rva against any other host walks into unmapped memory and takes the
// whole process down. The loader only loads plugins into the game, so this is
// belt and braces, but it costs one string compare at startup and it turns
// "wrong host" into a log line instead of an access violation.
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

bool prologueMatches(uintptr_t base, uintptr_t rva, const unsigned char* expected, size_t len) {
    const auto* actual = reinterpret_cast<const unsigned char*>(base + rva);
    return std::memcmp(actual, expected, len) == 0;
}

// Someone else's hook is already sitting on this entry point. The loader would
// pass the call to MinHook, which patches over whatever is there and orphans
// the earlier detour. Detect it and report instead.
bool alreadyHooked(uintptr_t base, uintptr_t rva) {
    const auto* p = reinterpret_cast<const unsigned char*>(base + rva);
    return p[0] == 0xE9 || p[0] == 0xEB;
}

// The game thread.
//
// UGameViewportClient::Tick is the one callback where every engine accessor we
// call is legal: GetAllActorsOfClass and the UClass getters assert on the game
// thread. It is also the reason this mod needs a hook at all - the draw
// callback runs on the render thread, where none of that is allowed.
//
// ImGui::NewFrame and UWorld::Tick are deliberately not used: the loader's own
// overlay already hooks ImGui::Render, and SN2LAN hooks the other two, so Tick
// is the collision-free anchor this plugin can still claim.
void detourTick(void* self, float deltaSeconds) {
    if (g_originalTick != nullptr) {
        g_originalTick(self, deltaSeconds);
    }
    if (!g_active.load(std::memory_order_relaxed)) {
        return;
    }

    // The camera gate has to be applied on the game thread, and it has to be
    // applied *before* refresh() so the engine sees it on the same frame the
    // drag starts. mouseHookDiscDragActive() only reads atomics published by
    // the hook thread, so calling it here is free.
    const bool dragActive = mouseHookDiscDragActive();
    g_reader.setLookLocked(dragActive);

    // Trace the gate's inputs on every edge, not every tick. A silent gate and a
    // working gate both end in "the camera did not turn", so the next run needs
    // to distinguish them from the log alone: `press` proves the hook swallowed
    // a press inside the disc, `drag` proves the gate was asked to engage.
    {
        static bool lastDrag = false;
        static uint32_t lastPresses = 0;
        static bool lastPublished = false;
        const uint32_t presses = mouseHookSwallowedPresses();
        const bool published = mouseHookConsumeDiscPublished();
        if (presses != lastPresses) {
            SN2MM_INFO("gate: hook swallowed press #%u (disc %s, drag %s)", presses,
                       published ? "published" : "not published", dragActive ? "on" : "off");
            lastPresses = presses;
        }
        if (dragActive != lastDrag) {
            SN2MM_INFO("gate: drag %s", dragActive ? "began" : "ended");
            lastDrag = dragActive;
        }
        if (published != lastPublished) {
            SN2MM_INFO("gate: disc %s", published ? "published" : "retracted");
            lastPublished = published;
        }
    }

    g_reader.refresh();
    const uint64_t n = g_tickCount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1) {
        SN2MM_INFO("game thread hook is live");
    }

    // The marker scan shares this callback because it reads the live object
    // graph, and this is the game thread. It rate-limits itself internally;
    // calling it every tick is how the interval gets measured honestly instead
    // of being tied to the render rate.
    const PlayerState& player = g_reader.player();
    if (player.valid) {
        // The position goes in because every distance is measured from it; the
        // heading goes in too, but the drawing code deliberately rotates by the
        // *live* heading instead (see drawMarkers): a heading half a second old
        // would lag the player arrow by up to 45 degrees mid-turn.
        g_markers.tick(g_reader.world(), player.location, player.heading, GetTickCount64());

        // Terrain shares the tick for the same reason the marker scan does, and
        // one more: it calls into the landscape components, which must not be
        // touched from the render thread. It samples a bounded slice per tick
        // and keeps its own cache, so passing every tick is right.
        g_terrain.tick(g_reader.world(), player.location, GetTickCount64());
    }
}

// The render thread. The loader calls this immediately before ImGui::Render, so
// everything appended to the draw list is turned into vertices this frame.
//
// `draw_list` is the live foreground list; `io` is the live ImGuiIO pointer the
// loader hands to every draw callback. The disc's layout still comes from the
// client rect (see Painter::width()), but the *pointer* comes from here: ImGui's
// own MousePos is the only position that agrees with the draw list we append to.
void drawCallback(void* drawList, void* io, void* user) {
    (void)user;
    if (!g_active.load(std::memory_order_relaxed)) {
        return;
    }

    // Input first: M decides whether anything is drawn this frame at all, the
    // wheel moves the zoom stop, and the stop has to be settled before the
    // markers are placed against it. All of it runs here because this is the only
    // code the mod runs on the render thread, and the config is not thread-safe
    // by design (one writer, one thread).
    //
    // pointerSample always fills the struct; its return value says whether the
    // position is usable this frame (cursor over the game window). When it is not,
    // the state is passed through anyway - the buttons are already cleared, so
    // settingsTick sees a pointer that is simply not over anything.
    const PointerState* pointer = nullptr;
    pointerSample(io, &pointer);
    if (pointer != nullptr) {
        // Confirms the cursor converts into a point inside the client rect, i.e.
        // that the mouse is in the same space as the draw list.
        pointerVerify();
        settingsTick(*pointer);
    } else {
        static const PointerState none;
        settingsTick(none);
    }

    g_painter.beginFrame(drawList);
    // Snapshot once per frame: the scan buffer can flip underneath us between
    // reading the pointer and reading the count, so both come from the same
    // publication.
    const MarkerSnapshot markers = g_markers.snapshot();
    // The terrain snapshot is copied too, not referenced: publication flips
    // `valid` and the sequence under this thread, and the pointer inside is
    // only stable while the copy came from one consistent publication.
    const TerrainSnapshot terrain = g_terrain.snapshot();
    minimapDraw(g_painter, g_reader.player(), markers, terrain, settings());
    // After the painter has a size, because the disc's centre and radius come
    // from it - a click handler that ran before this would use last frame's
    // geometry on the frame the window is resized.
    if (pointer != nullptr) {
        settingsMapClick(g_painter, g_reader.player(), *pointer);
    }
    // Tell the input hook which pixels belong to the map, so a click or drag
    // there does not also turn the camera. Published every frame because the
    // disc moves with the window and disappears with the map; the hook needs the
    // current circle, not the one from when the mod loaded.
    {
        float cx = 0.0f;
        float cy = 0.0f;
        float r = 0.0f;
        bool consuming = false;
        if (minimapDiscGeometry(g_painter, settings(), &cx, &cy, &r)) {
            POINT origin{static_cast<LONG>(cx), static_cast<LONG>(cy)};
            const HWND hwnd = gameWindow();
            if (hwnd != nullptr && ClientToScreen(hwnd, &origin)) {
                mouseHookSetConsumeDisc(true, static_cast<float>(origin.x),
                                        static_cast<float>(origin.y), r);
                consuming = true;
            }
        }
        if (!consuming) {
            mouseHookSetConsumeDisc(false, 0.0f, 0.0f, 0.0f);
        }
    }

    const uint64_t n = g_frameCount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1) {
        SN2MM_INFO("first frame drawn (%.0fx%.0f)", g_painter.width(), g_painter.height());
    }
}

bool installTickHook(uintptr_t base, const Sn2Api* api) {
    // Every RVA came from one specific executable. Hooking a different build
    // does not fail loudly in MinHook - the addresses are still mapped - it
    // freezes the engine instead. So check the prologue first.
    //
    // Only the opcode prefix is compared, never the bytes that encode an
    // address: kPrologue used to be 13 bytes and the last four were the
    // displacement of a `lea`, a value that moves whenever the linker lays the
    // image out slightly differently. Build 142521 shifted it while the
    // instructions themselves did not change at all.
    static constexpr unsigned char kTickPrologue[13] = {
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74};

    if (!prologueMatches(base, rva::RVA_GameViewportClient_Tick, kTickPrologue,
                         sizeof(kTickPrologue))) {
        SN2MM_ERROR("unsupported game build (UGameViewportClient::Tick prologue mismatch); "
                    "offsets.h is stale - re-run tools/gen_offsets.py - mod stays idle");
        return false;
    }
    if (alreadyHooked(base, rva::RVA_GameViewportClient_Tick)) {
        SN2MM_ERROR("UGameViewportClient::Tick is already patched by another mod; refusing to "
                    "orphan its detour - mod stays idle");
        return false;
    }

    g_tickTarget = reinterpret_cast<void*>(base + rva::RVA_GameViewportClient_Tick);

    void* original = nullptr;
    // The loader's hook manager rejects targets outside the game image, refuses
    // to install twice at one address, and keeps the hook owned by this plugin
    // so it is torn down with us. That is exactly what we need and the reason
    // this file no longer links MinHook.
    const int result = api->hook_install("UGameViewportClient::Tick", g_tickTarget,
                                        reinterpret_cast<void*>(&detourTick), &original);
    if (result != 0) {
        SN2MM_ERROR("hook_install(UGameViewportClient::Tick) failed (code %d)", result);
        g_tickTarget = nullptr;
        return false;
    }
    g_originalTick = reinterpret_cast<TickFn>(original);

    // Confirm the patch actually landed rather than being swallowed by a later
    // MinHook client.
    const auto* bytes = reinterpret_cast<const unsigned char*>(g_tickTarget);
    if (bytes[0] != 0xE9) {
        SN2MM_ERROR("hook enabled but the entry point is not patched (0x%02X)", bytes[0]);
        return false;
    }
    SN2MM_INFO("hooked UGameViewportClient::Tick at %p (trampoline %p)", g_tickTarget,
               reinterpret_cast<void*>(g_originalTick));
    return true;
}

bool start(const Sn2Api* api) {
    SN2MM_INFO("=== SN2 Minimap plugin starting (loader %s) ===",
               api->loader_version != nullptr ? api->loader_version() : "unknown");

    if (!hostIsGame()) {
        SN2MM_INFO("host is not the game executable; mod stays idle");
        return false;
    }

    const uintptr_t base = moduleBase();
    SN2MM_INFO("module base = %p", reinterpret_cast<void*>(base));

    // Settings come up before the painter: the disc's size and opacity are read
    // from the file, and there is no reason to draw one frame with the defaults
    // and then jump. A failure here is not fatal - the built-in defaults are a
    // complete, working configuration.
    if (!settingsInit()) {
        SN2MM_WARN("settings file unavailable; using built-in defaults");
    }

    if (!g_painter.init(base)) {
        SN2MM_ERROR("painter init failed; mod stays idle");
        return false;
    }
    if (!g_reader.init(base)) {
        SN2MM_ERROR("game reader init failed; mod stays idle");
        return false;
    }
    if (!g_markers.init(base)) {
        // Not fatal: the disc, the readout and the north marker all work
        // without the marker layer, and a partially resolved marker table is
        // exactly what a future game patch would produce. Say so and carry on.
        SN2MM_WARN("marker scanner init failed; markers disabled, disc still drawn");
    }
    if (!g_terrain.init(base)) {
        // Same policy as the markers: a missing landscape table costs the
        // bathymetry layer, not the radar.
        SN2MM_WARN("terrain sampler init failed; terrain layer disabled");
    }

    if (!installTickHook(base, api)) {
        return false;
    }

    // Drawing last: once register_draw succeeds the loader may call back on the
    // very next frame, so everything the callback reads must already be set up.
    const int drawResult = api->register_draw(&drawCallback, nullptr);
    if (drawResult != 0) {
        SN2MM_ERROR("register_draw failed (code %d); mod stays idle", drawResult);
        return false;
    }

    g_active.store(true, std::memory_order_relaxed);
    SN2MM_INFO("plugin ready: disc + markers + readout active");
    return true;
}

}  // namespace

}  // namespace sn2mm

SN2_PLUGIN_ENTRY(api) {
    if (api == nullptr || api->struct_size < sizeof(Sn2Api) || api->abi_version != SN2_ABI_VERSION) {
        return 1;
    }
    if (api->log == nullptr || api->hook_install == nullptr || api->register_draw == nullptr ||
        api->resolve_symbol == nullptr) {
        return 2;
    }

    sn2mm::g_api = api;
    sn2mm::g_apiCopy = *api;
    // From here on every log line goes to both sn2minimap.log and the loader's
    // log, so a failed startup is visible without knowing this mod keeps a file
    // of its own.
    sn2mm::logSetApi(&sn2mm::g_apiCopy);
    sn2mm::logOpen();

    return sn2mm::start(api) ? 0 : 3;
}
