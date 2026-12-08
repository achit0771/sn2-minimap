#include "game/game.h"

#include <windows.h>

#include "offsets.h"
#include "util/log.h"

namespace sn2mm {

namespace {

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
