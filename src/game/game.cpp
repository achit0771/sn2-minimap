#include "game/game.h"

#include <windows.h>

#include "offsets.h"
#include "util/log.h"
#include "util/symbols.h"

namespace sn2mm {

namespace {

// AActor::RootComponent sits at 0x1c0 in this build, read straight off the
// disassembly of GetActorLocation (`mov 0x1c0(%rcx),%rax`). We only use it for
// a diagnostic, never to compute a position, so a future shift costs us a
// misleading log line rather than wrong geometry.
constexpr std::ptrdiff_t kActorRootComponentOffset = 0x1c0;

// UEngine is a UObject, so a global GEngine is a UEngine**. Dereferencing it
// gives the live engine instance; it is null before the engine boots.
void* readGlobalObject(const void* slot) {
    if (slot == nullptr) {
        return nullptr;
    }
    return *reinterpret_cast<void* const*>(slot);
}

}  // namespace

bool GameReader::init(uintptr_t moduleBase) {

    // The globals first: everything below is a function pointer, but these are
    // data slots that live inside the image, so they are also the cheapest way
    // to prove the module base is right before calling anything through it.
    engineSlot_ = symbolAddress(moduleBase, rva::RVA_GEngine, "GEngine");
    worldSlot_ = symbolAddress(moduleBase, rva::RVA_GWorld, "GWorld");
    exitFlag_ = static_cast<const bool*>(
        symbolAddress(moduleBase, rva::RVA_GIsRequestingExit, "GIsRequestingExit"));
    engine_ = readGlobalObject(engineSlot_);
    SN2MM_INFO("GEngine at init = %p (expected null this early)", engine_);

    getFirstLocalPlayerController_ = reinterpret_cast<FnGetFirstLocalPlayerController>(
        symbolAddress(moduleBase, rva::RVA_Engine_GetFirstLocalPlayerController,
                      "GetFirstLocalPlayerController"));
    getPlayerPawn_ = reinterpret_cast<FnGetPlayerPawn>(
        symbolAddress(moduleBase, rva::RVA_GameplayStatics_GetPlayerPawn,
                      "UGameplayStatics::GetPlayerPawn"));
    getActorLocation_ = reinterpret_cast<FnGetActorLocation>(
        symbolAddress(moduleBase, rva::RVA_Actor_GetActorLocation,
                      "AActor::GetActorLocation"));
    getActorForwardVector_ = reinterpret_cast<FnGetActorForwardVector>(
        symbolAddress(moduleBase, rva::RVA_Actor_GetActorForwardVector,
                      "AActor::GetActorForwardVector"));
    getPawnViewLocation_ = reinterpret_cast<FnGetPawnViewLocation>(
        symbolAddress(moduleBase, rva::RVA_Pawn_GetPawnViewLocation,
                      "APawn::GetPawnViewLocation"));
    // UObject::GetWorld has no loader symbol; it is only used as a fallback when
    // the local controller has no pawn, so a stale RVA costs one log line.
    getWorld_ = reinterpret_cast<FnGetWorld>(
        symbolAddress(moduleBase, rva::RVA_UObject_GetWorld, nullptr));
    // SetIgnoreLookInput likewise: it is a one-byte counter bump inside
    // AController, not a symbol the loader needs for its own work.
    setIgnoreLookInput_ = reinterpret_cast<FnSetIgnoreLookInput>(
        symbolAddress(moduleBase, rva::RVA_Controller_SetIgnoreLookInput, nullptr));

    return engineSlot_ != nullptr && worldSlot_ != nullptr && exitFlag_ != nullptr &&
           getFirstLocalPlayerController_ != nullptr && getPlayerPawn_ != nullptr &&
           getActorLocation_ != nullptr && getActorForwardVector_ != nullptr;
}

void GameReader::setWorld(void* world) {
    world_ = world;
}

void GameReader::refresh() {
    // Once the engine starts shutting down, every pointer in the object graph is
    // suspect: worlds, controllers and pawns are freed in an order we do not
    // control, and GWorld keeps pointing at memory that is already gone. The
    // engine exposes its own "we are leaving" flag, so trust that instead of
    // trying to validate each pointer in turn.
    const bool exiting = exitFlag_ != nullptr && *exitFlag_;
    if (exiting) {
        snapshot_.valid = false;
        return;
    }

    // GEngine is populated after the engine starts, which is later than our
    // DllMain, so re-read it until it appears. It is a stable global after
    // that, so the read is cheap and idempotent.
    if (engine_ == nullptr) {
        engine_ = readGlobalObject(engineSlot_);
        if (engine_ == nullptr) {
            snapshot_.valid = false;
            return;
        }
        SN2MM_INFO("GEngine appeared: %p", engine_);
    }

    // GWorld is re-read every frame, not cached until null. It is replaced on
    // every level transition - returning to the lobby, loading a save, starting
    // a new game - and the pointer we cached then belongs to a world the engine
    // has already destroyed. Dereferencing it faults deep inside the engine's
    // object graph, which is how the first long run died:
    //   tbs.dll -> UGameplayStatics::GetPlayerPawn -> GetPlayerController
    //           -> UEngine::GetWorldFromContextObject -> access violation
    // The read is a single dereference, so there is no reason to cache it.
    void* world = readGlobalObject(worldSlot_);
    if (world != world_) {
        if (world == nullptr) {
            SN2MM_INFO("GWorld went null (level transition)");
        } else {
            SN2MM_INFO("GWorld changed: %p -> %p", world_, world);
        }
        world_ = world;
        // Both of these belong to the world we just dropped, so they die with
        // it. Clearing them forces a fresh resolve on the next line.
        playerController_ = nullptr;
        pawn_ = nullptr;
        // The new world brings a new controller, whose look-input counter
        // starts at zero: the old lock did not survive, so forget it instead of
        // thinking the engine is still locked.
        lookLockApplied_ = false;
        snapshot_.valid = false;
    }
    if (world_ == nullptr) {
        snapshot_.valid = false;
        return;
    }

    // Re-resolved whenever the block above cleared it, i.e. once per world.
    if (playerController_ == nullptr) {
        playerController_ = getFirstLocalPlayerController_(engine_, world_);
        if (playerController_ == nullptr) {
            snapshot_.valid = false;
            return;
        }
        SN2MM_INFO("local player controller = %p", playerController_);
    }

    // Look-input gate. Applied here, before the pawn is resolved, because it
    // belongs to the controller, not the pawn - it must stay correct across a
    // respawn. Only transitions are sent: the engine counts them, so a repeat
    // set(true) would need two set(false) to undo and the camera would stay
    // dead after the drag.
    if (setIgnoreLookInput_ != nullptr && lookLockWanted_ != lookLockApplied_) {
        setIgnoreLookInput_(playerController_, lookLockWanted_);
        lookLockApplied_ = lookLockWanted_;
        SN2MM_INFO("look input %s (controller %p)", lookLockWanted_ ? "locked" : "unlocked",
                   playerController_);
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
    // A pawn that is still spawning (or sitting in a menu level) has no root
    // component, and GetPawnViewLocation can return zero as well. Treating that
    // as a real position puts the player at 0,0 with valid = true: the disc
    // then draws an empty map with "深度 -0 米 / X 0 Y 0 Z 0" instead of the
    // honest "无世界". The origin is never a real world position, so a zero
    // vector here means there is nothing to draw yet.
    if (location.X == 0.0 && location.Y == 0.0 && location.Z == 0.0) {
        snapshot_.valid = false;
        return;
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
    // -0.0f formats as "-0": assigning literal 0.0f clears the sign bit without
    // moving any real value (sea level is Z = 0 and must read "深度 0 米").
    if (snapshot_.depth == 0.0f) {
        snapshot_.depth = 0.0f;
    }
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
