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
//   ticking      -> api->register_world_tick(callback)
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
#include <cmath>
#include <cstring>
#include <cstdio>

#include "game/game.h"
#include "game/markers.h"
#include "game/terrain.h"
#include "offsets.h"
#include "render/draw.h"
#include "render/basemap_resources.h"
#include "render/texture.h"
#include "ui/bigmap.h"
#include "ui/input.h"
#include "ui/gamewindow.h"
#include "ui/minimap.h"
#include "ui/mousehook.h"
#include "ui/perfpanel.h"
#include "ui/settings.h"
#include "ui/trail.h"
#include "ui/usermarks.h"
#include "util/log.h"
#include "util/symbols.h"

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
// Settings belong to the render thread. Only the latest radius crosses over.
std::atomic<int> g_terrainRadius{150};
TrailStore g_trail;

// The marks belong to a save, and the save can change without the game
// restarting, so the store re-checks which one is loaded. The check walks a
// directory, which is far too expensive for a frame; it rate-limits itself
// internally and is therefore called once per world tick rather than per frame.
UserMarkStore& g_userMarks = userMarks();

std::atomic<bool> g_active{false};
std::atomic<uint64_t> g_tickCount{0};
std::atomic<uint64_t> g_frameCount{0};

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

// The game thread.
//
// The loader owns the UWorld::Tick detour and fans it out to every registered
// plugin, so this is the only game-thread callback the mod needs - and the only
// one it may ask for. Every engine accessor called below (GetAllActorsOfClass,
// the landscape heightfield, the controller's look gate) asserts on the game
// thread; the draw callback runs on the render thread, where none of it is
// allowed.
//
// This used to be our own hook on UGameViewportClient::Tick. Moving to the
// loader's dispatcher removed the prologue check, the "already hooked" check
// and the trampoline call: the loader validates the build once for everyone,
// refuses a second hook on the same target, and calls the original before any
// plugin callback.
//
// `world` is the live UWorld the loader now hands us. It is deliberately *not*
// written into the reader: GameReader::refresh() detects a world change by
// comparing GWorld against the pointer it cached, and clearing the cached
// controller/pawn/look-lock on a change is what keeps a level transition from
// dereferencing freed objects. Pre-seeding that cache with the hinted world
// would make the change invisible and leave the stale pointers in place. So the
// hint is only compared, below, after refresh() has done its own bookkeeping.
void worldTickCallback(void* world, int tickType, float deltaSeconds, void* user) {
    (void)tickType;
    (void)deltaSeconds;
    (void)user;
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
    g_trail.setWorld(g_reader.world());
    const uint64_t n = g_tickCount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1) {
        SN2MM_INFO("world tick callback is live");
    }

    // The hint and the readers' own reading of GWorld should agree. They can
    // differ for one tick around a transition (the dispatcher captured the
    // world at the top of UWorld::Tick, GWorld may not have been updated yet),
    // so this is logged as an edge, not treated as an error.
    {
        static void* lastHint = nullptr;
        static void* lastMismatch = nullptr;
        if (world != lastHint) {
            SN2MM_INFO("world tick hint %p (reader has %p)", world, g_reader.world());
            lastHint = world;
        }
        if (world != g_reader.world() && g_reader.world() != lastMismatch) {
            lastMismatch = g_reader.world();
            SN2MM_WARN("world tick hint %p disagrees with GWorld %p", world, g_reader.world());
        }
    }

    // The marker scan shares this callback because it reads the live object
    // graph, and this is the game thread. It rate-limits itself internally;
    // calling it every tick is how the interval gets measured honestly instead
    // of being tied to the render rate.
    // Before the player check: the save can be swapped while no pawn exists yet
    // (loading screen), and that is exactly when the marks need to change files.
    g_userMarks.tick();

    // Only the game thread can register the prepared texture with the engine.
    if (!g_reader.exiting()) basemapResources().tick(uploadBasemap);

    const PlayerState& player = g_reader.player();
    if (player.valid) {
        // The position goes in because every distance is measured from it; the
        // heading goes in too, but the drawing code deliberately rotates by the
        // *live* heading instead (see drawMarkers): a heading half a second old
        // would lag the player arrow by up to 45 degrees mid-turn.
        // The pawn goes in so the scan can skip it: a teammate is the same
        // character class as the local player, so "is this actor a person?" is
        // not enough to answer "is this someone else?".
        g_markers.tick(g_reader.world(), player.location, player.heading, GetTickCount64(),
                       g_reader.pawn());

        // Terrain shares the tick for the same reason the marker scan does, and
        // one more: it calls into the landscape components, which must not be
        // touched from the render thread. It samples a bounded slice per tick
        // and keeps its own cache, so passing every tick is right.
        g_terrain.tick(g_reader.world(), player.location, GetTickCount64(),
                       g_terrainRadius.load(std::memory_order_relaxed));

        // The trail records where the player has been. It shares this tick for
        // the same reason the others do - it is the game thread, and the
        // position is the one the engine just wrote - but it needs no world
        // access at all: it only stores the point.
        //
        const TrailRecordingSettings trailCfg = trailRecordingSettings();
        g_trail.tick(player.location.X, player.location.Y, GetTickCount64(),
                     static_cast<double>(trailCfg.minutes) * 60000.0,
                     static_cast<double>(trailCfg.sampleMetres) * 100.0);
    }
}

// Diagnostic for "the minimap is not showing" reports. One line whenever the
// state changes, plus a five-second heartbeat while it is unchanged, so a log
// alone can tell a hidden disc from a drawn one (with the vertex delta, the
// layout rectangle and the client size). Runs on the render thread, where the
// config, the painter and the snapshots all live.
void minimapDiagnostic(int vtxBefore, int vtxAfter, const MarkerSnapshot& markers,
                       const TerrainSnapshot& terrain, bool bigMapOpen, TerrainCoverage coverage = {}) {
    const Config& cfg = settings();
    const PlayerState& player = g_reader.player();
    const Painter::DrawListStats stats = g_painter.drawListStats();

    float cx = 0.0f;
    float cy = 0.0f;
    float r = 0.0f;
    const bool haveGeometry = minimapDiscGeometry(g_painter, cfg, &cx, &cy, &r);

    const char* state = "drawn";
    if (bigMapOpen) {
        state = "skipped:big-map-open";
    } else if (!g_painter.ready()) {
        state = "hidden:painter-not-ready";
    } else if (!cfg.visible) {
        state = "hidden:visible-off";
    } else if (!player.valid) {
        state = "hidden:player-invalid";
    }

    const char* layer = bigMapOpen || !player.valid || !cfg.visible || !g_painter.ready()
                            ? "hidden"
                            : !cfg.showTerrain ? "disabled"
                            : cfg.terrainOpacity <= 0.0f ? "transparent"
                            : !terrain.valid ? "pending"
                            : coverage.filled == 0 ? "empty" : "available";
    char key[192];
    std::snprintf(key, sizeof(key), "%s|%s|%d|%d|%d|%d|%d|%d", state, layer, static_cast<int>(cx),
                  static_cast<int>(cy), static_cast<int>(r), markers.count,
                  static_cast<int>(g_painter.width()), static_cast<int>(g_painter.height()));
    static char lastKey[192] = "";
    static ULONGLONG lastBeat = 0;
    const ULONGLONG now = GetTickCount64();
    const bool changed = std::strcmp(key, lastKey) != 0;
    if (!changed && now - lastBeat < 5000) {
        return;
    }
    std::strncpy(lastKey, key, sizeof(lastKey) - 1);
    lastKey[sizeof(lastKey) - 1] = '\0';
    lastBeat = now;

    const int delta = (vtxBefore >= 0 && vtxAfter >= 0) ? (vtxAfter - vtxBefore) : -1;
    SN2MM_INFO("minimap diag: state=%s vtx %d -> %d (delta %d) total=%d; ready=%d visible=%d "
               "playerValid=%d pos=(%.1f,%.1f,%.1f)m heading=%.1f; geometry=%d cx=%.1f cy=%.1f "
               "r=%.1f scale=%.2f; client=%.0fx%.0f fromWindow=%d; zoom=%.0fm showTerrain=%d "
               "terrainValid=%d markers=%d; bigMap=%d; cfg size=%.0f margin=%.0f zoomStop=%d; "
               "terrainLayer=%s filledBlocks=%d/%d",
               state, vtxBefore, vtxAfter, delta, stats.vertices, g_painter.ready() ? 1 : 0,
               cfg.visible ? 1 : 0, player.valid ? 1 : 0, player.location.X / 100.0,
               player.location.Y / 100.0, player.location.Z / 100.0,
               player.heading * 57.29577951308232, haveGeometry ? 1 : 0, cx, cy, r,
               cfg.minimapScale, g_painter.width(), g_painter.height(),
               g_painter.haveClientSize() ? 1 : 0, cfg.rangeMetres(), cfg.showTerrain ? 1 : 0,
               terrain.valid ? 1 : 0, markers.count, bigMapOpen ? 1 : 0, cfg.size, cfg.margin,
               cfg.zoomStop, layer, coverage.filled, coverage.sampled);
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

    // Timed from here to the end of the callback: the readout claims to be this
    // plugin's own draw time, so it should not include the loader's work.
    LARGE_INTEGER perfFreq{};
    LARGE_INTEGER perfStart{};
    QueryPerformanceFrequency(&perfFreq);
    QueryPerformanceCounter(&perfStart);

    // Snapshot once per frame: the scan buffer can flip underneath us between
    // reading the pointer and reading the count, so both come from the same
    // publication.
    const MarkerSnapshot markers = g_markers.snapshot();
    // The terrain snapshot is copied too, not referenced: publication flips
    // `valid` and the sequence under this thread, and the pointer inside is
    // only stable while the copy came from one consistent publication.
    const TerrainSnapshot terrain = g_terrain.snapshot();
    // The render thread retains its own view. Refresh only when a visible map
    // uses it; unchanged revisions leave the positions untouched.
    const bool bigMapOpen = bigMapIsOpen();
    const Config& cfg = settings();
    g_terrainRadius.store(static_cast<int>(cfg.rangeMetres()), std::memory_order_relaxed);
    static TrailSnapshot trail;
    if (g_reader.player().valid && g_painter.ready() && cfg.showTrail &&
        (bigMapOpen ? cfg.trailOnBigMap : cfg.visible && cfg.trailOnDisc)) {
        g_trail.updateSnapshot(trail);
    }

    // The big map covers the screen, so when it is up the disc is not drawn at
    // all: two maps at once is a screen with no world left on it, and the disc
    // underneath the panel would only be painting pixels nobody can see.
    if (bigMapOpen) {
        if (pointer != nullptr) {
            bigMapTick(*pointer, g_reader.player());
            // After bigMapTick, so a press that became a pan is already known to
            // be a pan and the click path sees nothing. Before bigMapDraw, so the
            // frame that draws the new mark is the frame that created it.
            bigMapConsumeClick(g_painter, g_reader.player());
            bigMapMarkKeys();
        }
        bigMapDraw(g_painter, g_reader.player(), markers, trail, settings());
        minimapDiagnostic(-1, -1, markers, terrain, true);

        // One line every 30 frames while the panel is up. The basemap is drawn
        // in one unbounded batch, and the only way to tell "the merge is
        // wasteful" from "ImGui refused the rest of the geometry" is to read
        // back the list's own counters: a vertex count pinned at 65535 with
        // indices at 65535 means the batch overflowed and everything after it
        // was dropped, not that the merge produced few rectangles.
        static int statsTick = 0;
        if ((statsTick++ % 30) == 0) {
            const Painter::DrawListStats st = g_painter.drawListStats();
            SN2MM_INFO("drawlist: vtx %d idx %d cmd %d curidx %u flags 0x%X", st.vertices,
                       st.indices, st.commands, st.currentIdx, st.flags);
        }
    } else {
        const int vtxBefore = g_painter.drawListStats().vertices;
        const auto coverage = minimapDraw(g_painter, g_reader.player(), markers, terrain, trail,
                                          settings());
        minimapDiagnostic(vtxBefore, g_painter.drawListStats().vertices, markers, terrain, false,
                          coverage);
    }
    // After the painter has a size, because the disc's centre and radius come
    // from it - a click handler that ran before this would use last frame's
    // geometry on the frame the window is resized.
    if (pointer != nullptr && !bigMapIsOpen()) {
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

        if (bigMapIsOpen()) {
            // The big map is a rectangle and the hook knows one circle. A circle
            // that contains the rectangle is the wrong shape in the corners: the
            // camera would also stop turning in the four arcs just outside the
            // panel. That is the safe direction to be wrong in - a corner where
            // looking around stalls is obvious the moment it happens and costs
            // one keypress to get out of (M), whereas a drag that starts on the
            // panel and turns the camera is silent.
            float x0 = 0.0f;
            float y0 = 0.0f;
            float x1 = 0.0f;
            float y1 = 0.0f;
            if (bigMapPanelRect(g_painter, &x0, &y0, &x1, &y1)) {
                cx = (x0 + x1) * 0.5f;
                cy = (y0 + y1) * 0.5f;
                const float hw = (x1 - x0) * 0.5f;
                const float hh = (y1 - y0) * 0.5f;
                r = std::sqrt(hw * hw + hh * hh);
                consuming = true;
            }
        } else if (g_reader.player().valid &&
                   minimapDiscGeometry(g_painter, settings(), &cx, &cy, &r)) {
            // 主界面 / 未进世界时小地图不绘制，也就不应该吞掉这个区域的鼠标点击。
            consuming = true;
        }

        if (consuming) {
            POINT origin{static_cast<LONG>(cx), static_cast<LONG>(cy)};
            const HWND hwnd = gameWindow();
            if (hwnd != nullptr && ClientToScreen(hwnd, &origin)) {
                mouseHookSetConsumeDisc(true, static_cast<float>(origin.x),
                                        static_cast<float>(origin.y), r);
            } else {
                mouseHookSetConsumeDisc(false, 0.0f, 0.0f, 0.0f);
            }
        } else {
            mouseHookSetConsumeDisc(false, 0.0f, 0.0f, 0.0f);
        }
    }

    // The performance overlay is drawn last so its vertex cost is counted in the
    // frame it measures, and it is the one thing that must stay readable when
    // everything else is in trouble.
    {
        LARGE_INTEGER done{};
        QueryPerformanceCounter(&done);
        if (perfFreq.QuadPart > 0) {
            perfPanelSample(1000.0f * static_cast<float>(done.QuadPart - perfStart.QuadPart) /
                            static_cast<float>(perfFreq.QuadPart));
        }
        perfPanelDraw(g_painter, settings());
    }

    const uint64_t n = g_frameCount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1) {
        SN2MM_INFO("first frame drawn (%.0fx%.0f)", g_painter.width(), g_painter.height());
    }
}

// No prologue check and no "already hooked" check here any more. Both existed
// because this plugin used to detour the function itself, and both were only
// ever as good as the RVA table: hooking a different build does not fail
// loudly, it freezes the engine. The loader now owns that single detour, so it
// validates the build once (its own engine_offsets.h carries the prologue) and
// its hook manager refuses a second hook on the same target. What is left for
// us is one registration call.
bool registerWorldTick(const Sn2Api* api) {
    if (api->register_world_tick == nullptr) {
        SN2MM_ERROR("loader has no register_world_tick; mod stays idle");
        return false;
    }
    const int result = api->register_world_tick(&worldTickCallback, nullptr);
    if (result != 0) {
        SN2MM_ERROR("register_world_tick failed (code %d); mod stays idle", result);
        return false;
    }
    // The loader logs "registered world tick callback" itself, once per plugin,
    // so this line says something the loader's does not: that the callback we
    // handed over is this mod's own function.
    SN2MM_INFO("world tick wired to the loader dispatcher (%p)", reinterpret_cast<void*>(&worldTickCallback));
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

    // Give every reader below a second opinion on its addresses. The loader
    // owns the symbol table that its own hooks are installed from, so when it
    // and our offsets.h disagree, ours is the copy that was built from a
    // different game build. The summary line goes out after init so the counts
    // cover everything this plugin resolves.
    symbolsResetStats();
    symbolsSetLoader(api->resolve_symbol);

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

    SN2MM_INFO("basemap: idle until first open (no pixels or texture allocated)");

    // The marks are per save and are the only state this mod owns, so the bind is
    // logged with the file it picked: a wrong save id is invisible until someone
    // notices their marks are gone, and the log line is the only way to see it.
    g_userMarks.init(settings().marksSaveId);

    if (!registerWorldTick(api)) {
        return false;
    }

    {
        const SymbolStats stats = symbolsStats();
        SN2MM_INFO("symbols: %d from loader, %d local-only, %d mismatched, %d unresolved",
                   stats.fromLoader, stats.localOnly, stats.mismatched, stats.unresolved);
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
    // The two services this plugin cannot work without: somewhere to draw and
    // somewhere to touch the object graph from the game thread. `hook_install`
    // is deliberately not required any more - the plugin makes no hooks of its
    // own, so an older loader that has the hook manager but no world-tick
    // dispatcher must fail here rather than start and draw a frozen disc.
    if (api->log == nullptr || api->register_world_tick == nullptr ||
        api->register_draw == nullptr || api->resolve_symbol == nullptr) {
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
