// game.h - reads player state out of the running game.
//
// All access goes through functions whose addresses came from the shipped PDB,
// so nothing here relies on struct member offsets we would have to guess. The
// chain is:
//
//   UWorld*  (captured by the UWorld::Tick detour)
//     -> UEngine::GetFirstLocalPlayerController(world)   -> APlayerController*
//     -> UGameplayStatics::GetPlayerPawn(world, 0)       -> APawn*
//     -> AActor::GetActorLocation() / GetActorForwardVector()
//
// Calls must happen on the game thread. The Tick detour is the game thread, so
// refresh() is called from there and the renderer only ever reads the snapshot.
#pragma once

#include <cstdint>

#include "game/types.h"

namespace sn2mm {

struct PlayerState {
    bool valid = false;
    FVector location;   // world-space, centimetres
    FVector forward;    // unit vector
    double heading = 0.0;  // radians, atan2(forward.Y, forward.X)
    float depth = 0.0f;    // metres below the surface (positive = deeper)
    uint64_t updatedTick = 0;
};

class GameReader {
public:
    bool init(uintptr_t moduleBase);

    // Stores the world pointer handed to us by the Tick detour. Cheap enough to
    // call every frame; it only records the pointer.
    void setWorld(void* world);

    // Pulls fresh player state. Must be called on the game thread.
    void refresh();

    // Latest snapshot. Safe to read from any thread.
    const PlayerState& player() const { return snapshot_; }

    bool haveWorld() const { return world_ != nullptr; }
    bool exiting() const { return exitFlag_ && *exitFlag_; }

    // The live world pointer, or null outside a level. The marker scanner needs
    // it as the world context for GetAllActorsOfClass; it is the same pointer
    // refresh() just validated, so callers can trust it for the rest of the
    // game-thread callback.
    void* world() const { return world_; }
    // The local player's own pawn actor. Needed to tell "another player" apart
    // from "me" when scanning for teammates - both are the same class.
    const void* pawn() const { return pawn_; }

    // Look-input gate, applied in the next refresh(). While it is on, the game
    // ignores camera-look deltas, which is the only way to stop a drag that
    // starts on the map from spinning the camera: the deltas come from raw
    // input and are read before any window message we could swallow.
    //
    // The engine keeps this as a *counter* (`movzx eax,[rcx+0x37a]` then a
    // saturating add), so an unbalanced pair of calls leaves the camera dead
    // for the rest of the session. Transitions alone are sent, never repeats.
    void setLookLocked(bool locked) { lookLockWanted_ = locked; }

private:
    void* world_ = nullptr;
    void* playerController_ = nullptr;
    void* pawn_ = nullptr;

    // The three globals, resolved once at init. They are addresses of the
    // *slots*, not of the objects: GEngine is a UEngine** and GWorld a
    // UWorldProxy, both of which start null and are filled in later.
    void* engineSlot_ = nullptr;
    void* worldSlot_ = nullptr;
    const bool* exitFlag_ = nullptr;

    PlayerState snapshot_;

    using FnGetFirstLocalPlayerController = void* (*)(void* engine, const void* world);
    using FnGetPlayerPawn = void* (*)(const void* worldContext, int playerIndex);
    // Both return TVector<double> (24 bytes) by value, which MSVC x64 returns
    // through a hidden buffer. On a *member* function `this` still arrives in
    // RCX and the hidden buffer goes to RDX - the reverse of the Itanium ABI.
    // Verified in the shipped binary:
    //   AActor::GetActorLocation   0x041A2A20 -> mov 0x1c0(%rcx),%rax ... movups %xmm0,(%rdx)
    //   AActor::GetForwardVector   0x066F72B0 -> mov 0x1c0(%rcx),%rcx ... mov %rdx,%rbx
    // So declaring these as free functions with (self, out) is what makes the
    // registers line up. Getting this order wrong writes the vector over the
    // actor's vtable instead of the output buffer.
    using FnGetActorLocation = void (*)(const void* self, FVector* out);
    using FnGetActorForwardVector = void (*)(const void* self, FVector* out);
    using FnGetPawnViewLocation = void (*)(const void* self, FVector* out);
    using FnGetWorld = void* (*)(const void* object);
    using FnSetIgnoreLookInput = void (*)(void* self, bool ignore);

    FnGetFirstLocalPlayerController getFirstLocalPlayerController_ = nullptr;
    FnGetPlayerPawn getPlayerPawn_ = nullptr;
    FnGetActorLocation getActorLocation_ = nullptr;
    FnGetActorForwardVector getActorForwardVector_ = nullptr;
    FnGetPawnViewLocation getPawnViewLocation_ = nullptr;
    FnGetWorld getWorld_ = nullptr;
    FnSetIgnoreLookInput setIgnoreLookInput_ = nullptr;

    // What the engine currently believes, so only transitions are sent. False
    // also means "no lock outstanding", which is what clearing it on teardown
    // relies on.
    bool lookLockWanted_ = false;
    bool lookLockApplied_ = false;

    void* engine_ = nullptr;
};

}  // namespace sn2mm
