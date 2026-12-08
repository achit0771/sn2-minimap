#include "game/game.h"

#include <windows.h>

#include "offsets.h"
#include "util/log.h"

namespace sn2mm {

namespace {

// AActor::RootComponent sits at 0x1c0 in this build, read straight off the
// disassembly of GetActorLocation (`mov 0x1c0(%rcx),%rax`). We only use it for
// a diagnostic, never to compute a position, so a future shift costs us a
// misleading log line rather than wrong geometry.
constexpr std::ptrdiff_t kActorRootComponentOffset = 0x1c0;

// UEngine is a UObject, so a global GEngine is a UEngine**. Dereferencing it
// gives the live engine instance; it is null before the engine boots.
void* readGlobalObject(uintptr_t base, uintptr_t rva) {
    void** slot = reinterpret_cast<void**>(base + rva);
    if (slot == nullptr) {
        return nullptr;
    }
    return *slot;
}

}  // namespace

bool GameReader::init(uintptr_t moduleBase) {
    base_ = moduleBase;
    engine_ = readGlobalObject(moduleBase, rva::RVA_GEngine);
    SN2MM_INFO("GEngine at init = %p (expected null this early)", engine_);

    getFirstLocalPlayerController_ = reinterpret_cast<FnGetFirstLocalPlayerController>(
        moduleBase + rva::RVA_Engine_GetFirstLocalPlayerController);
    getPlayerPawn_ = reinterpret_cast<FnGetPlayerPawn>(
        moduleBase + rva::RVA_GameplayStatics_GetPlayerPawn);
    getActorLocation_ = reinterpret_cast<FnGetActorLocation>(
        moduleBase + rva::RVA_Actor_GetActorLocation);
    getActorForwardVector_ = reinterpret_cast<FnGetActorForwardVector>(
        moduleBase + rva::RVA_Actor_GetActorForwardVector);
    getPawnViewLocation_ =
        reinterpret_cast<FnGetPawnViewLocation>(moduleBase + rva::RVA_Pawn_GetPawnViewLocation);
    getWorld_ = reinterpret_cast<FnGetWorld>(moduleBase + rva::RVA_UObject_GetWorld);

    return getFirstLocalPlayerController_ != nullptr && getPlayerPawn_ != nullptr &&
           getActorLocation_ != nullptr && getActorForwardVector_ != nullptr;
}

void GameReader::setWorld(void* world) {
    world_ = world;
}

void GameReader::refresh() {
    // GEngine is populated after the engine starts, which is later than our
    // DllMain, so re-read it until it appears. It is a stable global after
    // that, so the read is cheap and idempotent.
    if (engine_ == nullptr) {
        engine_ = readGlobalObject(base_, rva::RVA_GEngine);
        if (engine_ == nullptr) {
            snapshot_.valid = false;
            return;
        }
        SN2MM_INFO("GEngine appeared: %p", engine_);
    }

    // GWorld is read every frame rather than cached: it goes null while a level
    // transition is in flight, and a stale pointer across that window points at
    // a torn-down world. Reading the global is one dereference.
    if (world_ == nullptr) {
        world_ = readGlobalObject(base_, rva::RVA_GWorld);
        if (world_ != nullptr) {
            SN2MM_INFO("GWorld appeared: %p", world_);
        }
    }
    if (world_ == nullptr) {
        snapshot_.valid = false;
        return;
    }

    // The controller survives the whole session, so resolve it once.
    if (playerController_ == nullptr) {
        playerController_ = getFirstLocalPlayerController_(engine_, world_);
        if (playerController_ == nullptr) {
            snapshot_.valid = false;
            return;
        }
        SN2MM_INFO("local player controller = %p", playerController_);
    }

    // The controller survives the whole session, but the pawn does not: dying,
    // respawning or switching vehicles replaces it, and a cached pointer would
    // then read freed memory. Re-resolving it every frame is a couple of
    // pointer dereferences, which is cheap next to being wrong.
    void* pawn = getPlayerPawn_(world_, 0);
    if (pawn == nullptr) {
        snapshot_.valid = false;
        return;
    }
    if (pawn != pawn_) {
        pawn_ = pawn;
        SN2MM_INFO("player pawn = %p", pawn_);
    }

    FVector location;
    FVector forward;
    getActorLocation_(pawn_, &location);
    getActorForwardVector_(pawn_, &forward);

    // AActor::GetActorLocation returns (0,0,0) when the actor has no root
    // component - the shipped binary takes an early-out to a zero constant in
    // that case (0x041A2A20: `mov 0x1c0(%rcx),%rax ; test %rax,%rax ; je
    // <zero-constant>`), and GetActorForwardVector likewise falls back to
    // (1,0,0). A real world position is never exactly the origin, so a zero
    // vector here means the fast path did not apply and we need the eye
    // position instead. Snapping to the origin instead would silently put the
    // player at 0,0 on the map.
    const bool locationMissing = location.X == 0.0 && location.Y == 0.0 && location.Z == 0.0;
    if (locationMissing && getPawnViewLocation_ != nullptr) {
        getPawnViewLocation_(pawn_, &location);
    }

    // The root component pointer is what GetActorLocation dereferences; logging
    // it once makes a "pawn is not a real actor" failure obvious in the log
    // instead of looking like a coordinate bug.
    static const void* loggedRoot = nullptr;
    if (locationMissing) {
        const void* root =
            *reinterpret_cast<void* const*>(static_cast<const char*>(pawn) + kActorRootComponentOffset);
        if (root != loggedRoot) {
            loggedRoot = root;
            SN2MM_WARN("pawn %p has no usable location (root component %p); using view location",
                       pawn, root);
        }
    }

    snapshot_.location = location;
    snapshot_.forward = forward;
    snapshot_.heading = headingOf(forward);
    // Raw axes, in metres. Which component is "up" has to be settled by
    // comparing these numbers against the game's own coordinate readout at a
    // known landmark, so log them instead of trusting a guess.
    snapshot_.depth = static_cast<float>(-location.Z / 100.0);
    snapshot_.valid = true;
    ++snapshot_.updatedTick;

    // Sample the raw vector every couple of seconds: enough to calibrate the
    // axes from the log alone, sparse enough not to flood it at 60 fps.
    static uint64_t lastLog = 0;
    const uint64_t now = GetTickCount64();
    if (now - lastLog > 2000) {
        lastLog = now;
        SN2MM_INFO("player raw: X=%.1f Y=%.1f Z=%.1f (m)  fwd=(%.2f %.2f %.2f) heading=%.1f deg",
                   location.X / 100.0, location.Y / 100.0, location.Z / 100.0, forward.X,
                   forward.Y, forward.Z, snapshot_.heading * 57.29577951308232);
    }
}

}  // namespace sn2mm
