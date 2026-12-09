#include "hooks.h"

#include <windows.h>

#include <atomic>
#include <cstring>

#include "MinHook.h"
#include "game/game.h"
#include "offsets.h"
#include "render/draw.h"
#include "ui/minimap.h"
#include "util/log.h"

namespace sn2mm {

namespace {

std::atomic<bool> g_installed{false};
std::atomic<bool> g_active{false};

Painter* g_painter = nullptr;
GameReader* g_reader = nullptr;
MarkerScanner* g_markers = nullptr;

using TickFn = void (*)(void* self, float deltaSeconds);
using RenderFn = void (*)();

TickFn g_originalTick = nullptr;
RenderFn g_originalRender = nullptr;

void* g_tickTarget = nullptr;
void* g_renderTarget = nullptr;

std::atomic<uint64_t> g_tickCount{0};
std::atomic<uint64_t> g_frameCount{0};

// Two hooks, two jobs, deliberately separate.
//
// UGameViewportClient::Tick is the game thread: that is where the player state
// is sampled, because every engine accessor we call has to run there.
//
// ImGui::Render is the render side: it is the last call of a frame, so appending
// to the foreground draw list right before it means the commands are turned into
// vertices immediately and land in this frame rather than the next one.
//
// Neither of these is ImGui::NewFrame or UWorld::Tick. SN2LAN - the LAN mod this
// project borrows its loading technique from - hooks both of those. Two MinHook
// clients on the same target do not chain: the second patch overwrites the
// first, the earlier detour is orphaned and never runs again. That is exactly
// what happened on the first live test: both entry points were patched (E9) but
// the relay resolved into dwmapi.dll, not into us. Tick and Render are untouched
// by SN2LAN, so they are collision-free anchors.
void detourTick(void* self, float deltaSeconds) {
    if (g_originalTick != nullptr) {
        g_originalTick(self, deltaSeconds);
    }
    if (g_active.load(std::memory_order_relaxed) && g_reader != nullptr) {
        g_reader->refresh();
        const uint64_t n = g_tickCount.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n == 1) {
            SN2MM_INFO("game thread hook is live");
        }

        // The marker scan shares this callback because GetAllActorsOfClass and
        // the UClass accessors are game-thread-only, and this is the game
        // thread. It rate-limits itself internally; calling it every tick is
        // how the interval gets measured honestly instead of being tied to the
        // render rate.
        if (g_markers != nullptr) {
            const PlayerState& player = g_reader->player();
            if (player.valid) {
                // The position goes in because every distance is measured from
                // it; the heading goes in too, but the drawing code deliberately
                // rotates by the *live* heading instead (see drawMarkers): a
                // heading half a second old would lag the player arrow by up to
                // 45 degrees mid-turn.
                g_markers->tick(g_reader->world(), player.location, player.heading,
                                GetTickCount64());
            }
        }
    }
}

void detourRender() {
    if (g_active.load(std::memory_order_relaxed) && g_painter != nullptr && g_reader != nullptr) {
        g_painter->beginFrame();
        // Snapshot once per frame: the scan buffer can flip underneath us
        // between reading the pointer and reading the count, so both come from
        // the same publication.
        const MarkerSnapshot markers = g_markers != nullptr ? g_markers->snapshot()
                                                            : MarkerSnapshot{};
        minimapDraw(*g_painter, g_reader->player(), markers);

        const uint64_t n = g_frameCount.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n == 1) {
            SN2MM_INFO("first frame drawn (%.0fx%.0f)", g_painter->width(), g_painter->height());
        }
    }
    if (g_originalRender != nullptr) {
        g_originalRender();
    }
}

bool prologueMatches(uintptr_t base, uintptr_t rva, const unsigned char* expected, size_t len) {
    const auto* actual = reinterpret_cast<const unsigned char*>(base + rva);
    return std::memcmp(actual, expected, len) == 0;
}

// Someone else's hook is already sitting on this entry point. MinHook would
// happily patch over it and orphan their detour, which breaks their mod
// silently. Detect it and report instead of doing that.
bool alreadyHooked(uintptr_t base, uintptr_t rva) {
    const auto* p = reinterpret_cast<const unsigned char*>(base + rva);
    return p[0] == 0xE9 || p[0] == 0xEB;
}

bool createHook(const char* name, void* target, void* detour, void** original) {
    const MH_STATUS status = MH_CreateHook(target, detour, original);
    if (status != MH_OK) {
        SN2MM_ERROR("MH_CreateHook(%s) failed: %s", name, MH_StatusToString(status));
        return false;
    }
    return true;
}

}  // namespace

bool hooksInstalled() {
    return g_installed.load();
}

bool hooksInstall(uintptr_t moduleBase, Painter* painter, GameReader* reader,
                  MarkerScanner* markers) {
    if (g_installed.load()) {
        return true;
    }
    if (painter == nullptr || reader == nullptr || markers == nullptr) {
        return false;
    }
    g_painter = painter;
    g_reader = reader;
    g_markers = markers;

    // Every RVA came from one specific executable. Hooking a different build
    // does not fail loudly in MinHook - the addresses are still mapped - it
    // freezes the engine instead. So check the prologues first.
    // Only the opcode prefix is compared, never the bytes that encode an
    // address. kRenderPrologue used to be 13 bytes long and the last four were
    // the displacement of `lea r13, [rip+X]` - a value that moves whenever the
    // linker lays the image out slightly differently. Build 142521 shifted it
    // from 0x07BF0D83 to 0x07BF4D43 while the instructions themselves did not
    // change at all, so the full-width compare reported a false mismatch and
    // the mod refused to load on a build it could have hooked fine.
    static constexpr unsigned char kTickPrologue[13] = {
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74};
    // 41 55                push r13
    // 48 83 EC 50          sub  rsp, 0x50
    // 4C 8B 2D             lea  r13, [rip+disp32]   <- disp32 deliberately excluded
    static constexpr unsigned char kRenderPrologue[9] = {
        0x41, 0x55, 0x48, 0x83, 0xEC, 0x50, 0x4C, 0x8B, 0x2D};

    const bool tickOk = prologueMatches(moduleBase, rva::RVA_GameViewportClient_Tick, kTickPrologue,
                                        sizeof(kTickPrologue));
    const bool renderOk = prologueMatches(moduleBase, rva::RVA_ImGui_Render, kRenderPrologue,
                                          sizeof(kRenderPrologue));

    if (!tickOk || !renderOk) {
        SN2MM_ERROR("unsupported game build (UGameViewportClient::Tick %s, ImGui::Render %s); "
                    "offsets.h is stale - re-run tools/gen_offsets.py - mod stays idle",
                    tickOk ? "ok" : "MISMATCH", renderOk ? "ok" : "MISMATCH");
        return false;
    }

    if (alreadyHooked(moduleBase, rva::RVA_GameViewportClient_Tick) ||
        alreadyHooked(moduleBase, rva::RVA_ImGui_Render)) {
        SN2MM_ERROR("a hook target is already patched by another mod; refusing to orphan its "
                    "detour - mod stays idle");
        return false;
    }
    SN2MM_INFO("prologues verified; installing hooks");

    const MH_STATUS initStatus = MH_Initialize();
    if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
        SN2MM_ERROR("MH_Initialize failed: %s", MH_StatusToString(initStatus));
        return false;
    }

    g_tickTarget = reinterpret_cast<void*>(moduleBase + rva::RVA_GameViewportClient_Tick);
    if (!createHook("UGameViewportClient::Tick", g_tickTarget, reinterpret_cast<void*>(&detourTick),
                    reinterpret_cast<void**>(&g_originalTick))) {
        return false;
    }

    g_renderTarget = reinterpret_cast<void*>(moduleBase + rva::RVA_ImGui_Render);
    if (!createHook("ImGui::Render", g_renderTarget, reinterpret_cast<void*>(&detourRender),
                    reinterpret_cast<void**>(&g_originalRender))) {
        MH_RemoveHook(g_tickTarget);
        g_tickTarget = nullptr;
        return false;
    }

    const MH_STATUS enableStatus = MH_EnableHook(MH_ALL_HOOKS);
    if (enableStatus != MH_OK) {
        SN2MM_ERROR("MH_EnableHook failed: %s", MH_StatusToString(enableStatus));
        return false;
    }

    // Confirm the patches actually landed rather than being swallowed by a
    // later MinHook client.
    const auto* tickBytes = reinterpret_cast<const unsigned char*>(g_tickTarget);
    const auto* renderBytes = reinterpret_cast<const unsigned char*>(g_renderTarget);
    if (tickBytes[0] != 0xE9 || renderBytes[0] != 0xE9) {
        SN2MM_ERROR("hooks enabled but entry points are not patched (tick 0x%02X, render 0x%02X) - "
                    "another mod likely overwrote them",
                    tickBytes[0], renderBytes[0]);
        return false;
    }

    g_installed.store(true);
    g_active.store(true);
    SN2MM_INFO("hooks installed and enabled");
    return true;
}

void hooksDisable() {
    // Only flip the flag. Uninstalling MinHook here would suspend every thread,
    // and DllMain runs under the loader lock - an immediate deadlock.
    g_active.store(false);
}

}  // namespace sn2mm
