// markers.h - finds the beacons, vehicles and bases worth putting on the disc.
//
// Why this does not use GetAllActorsOfClass
// -----------------------------------------
// The first version asked the engine for five UClasses (UWEPingMarker,
// ASN2PossessableVehicle, ASN2Trident, ASN2SubmersibleActor,
// AUWESculpturalBaseActor) and got an empty array every time. Reading the live
// world from outside the process settled it: all five class pointers resolve
// correctly with the right names and a valid CDO, and *none of them has a single
// instance*. The game does not use those classes - beacons are
// BP_Beacon_Scannable_C, bases are a pile of BP_BaseModule_* actors, and there
// are no vehicle instances at all until the player builds one.
//
// So the scan walks the level's actor array directly and classifies by class
// name, which is what the blueprint assets actually are. That needs no class
// pointers, no TSubclassOf, and no engine-allocated array to hand back.
//
// Scanning is deliberately *not* per frame: it walks every actor in the world.
// The render thread therefore reads a snapshot the game thread publishes, and
// never touches the engine.
#pragma once

#include <atomic>
#include <cstdint>

#include "game/types.h"

namespace sn2mm {

enum class MarkerKind : uint8_t {
    Beacon = 0,    // BP_Beacon_Scannable_C, scanner/narrative signals
    Vehicle = 1,   // Tadpole / Trident / submersibles
    Base = 2,      // one dot per base, clustered from its module actors
    Teammate = 3,  // another player's character, in a multiplayer session
};

constexpr int kMarkerKindCount = 4;

// "Is this actor the local player?" The only way to answer it is by identity: a
// teammate is an ASN2PlayerCharacter exactly like the local pawn, so the class
// name cannot tell them apart, and getting it wrong is silent in both
// directions - the player's own dot sits on the arrow at 0 m, or every teammate
// vanishes. It is a free function so the rule can be tested without a live
// world.
inline bool isLocalPlayerActor(const void* actor, const void* selfPawn) {
    return selfPawn != nullptr && actor == selfPawn;
}

// Fixed capacity: a snapshot is published as one unit, so it has to have a
// compile-time size. The disc only covers up to 400 m; anything near that is far
// more than 96 points, and the scan drops the furthest when it overflows.
constexpr int kMaxMarkers = 96;

struct Marker {
    FVector location;             // world space, centimetres
    float distanceMetres = 0.0f;  // from the scan origin, measured once
    MarkerKind kind = MarkerKind::Beacon;
};

// One complete scan, published as a unit.
//
// `origin` is here because every distance in `markers` was measured from it, so
// the disc has to be drawn around the same point; mixing a stale distance with a
// live position makes a dot and its label disagree, and at 150 m that reads as a
// marker that is "drifting".
//
// `heading` is recorded for diagnostics only. The disc is heading-up and the
// player arrow spins with the live heading, so drawing markers rotated by a
// heading up to half a second old would lag the whole layer by as much as 45
// degrees during a turn. drawMarkers() therefore rotates by the current frame's
// heading and uses only `origin` from here.
struct MarkerSnapshot {
    const Marker* markers = nullptr;
    int count = 0;
    FVector origin;       // player position when the scan ran, centimetres
    double heading = 0.0;  // player heading when the scan ran, radians
    uint64_t sequence = 0;  // scan ordinal, 1-based; 0 means "never scanned"
};

class MarkerScanner {
public:
    bool init(uintptr_t moduleBase);

    // Rescans if `nowMs` is far enough past the previous scan. Must be called
    // from the game thread: it reads the live object graph.
    // `selfPawn` is the local player's own character actor. A teammate is an
    // ASN2PlayerCharacter too, so the class name alone cannot tell "someone else"
    // from "me" - without this the disc would draw a dot on the player's own
    // position, permanently at 0 m.
    void tick(void* world, const FVector& playerLocation, double heading, uint64_t nowMs,
              const void* selfPawn = nullptr);

    // The most recently published scan. Before the first one completes,
    // count == 0 and markers == nullptr. Safe from the render thread: the game
    // thread writes the other buffer, so the one being read is never mutated.
    MarkerSnapshot snapshot() const;

private:
    // Appends a marker at `written`, or replaces the furthest one when the array
    // is full, and returns the new count. Never returns more than kMaxMarkers.
    static int publish(Marker* out, int written, const FVector& location, const FVector& origin,
                       MarkerKind kind);

    uintptr_t base_ = 0;
    // init() succeeded: the name resolver is usable. tick() checks this before
    // walking the object graph, because dllmain deliberately keeps running with
    // the disc when the scanner cannot start.
    bool ready_ = false;

    // FNameEntryId -> FNameEntry*, then FNameEntry -> wchar_t[256]. Going
    // through the engine's own accessors means the pool layout (blocks, shards,
    // compressed ids) does not have to be reimplemented here.
    using FnGetEntry = const void* (*)(uint32_t nameId);
    using FnEntryGetName = void (*)(const void* self, wchar_t* out);

    FnGetEntry getEntry_ = nullptr;
    FnEntryGetName entryGetName_ = nullptr;

    // Double buffer: the writer fills the slot that is not published, then
    // flips `published_` with one release store. The reader only ever touches
    // the published slot. No lock, so the game thread never blocks on a render
    // thread that might be preempted mid-frame.
    Marker markers_[2][kMaxMarkers];
    FVector origins_[2];
    double headings_[2] = {0.0, 0.0};
    int counts_[2] = {0, 0};
    std::atomic<int> published_{-1};

    uint64_t lastScanMs_ = 0;
    // The world the published markers were measured in. A level transition
    // swaps this pointer, and markers from the previous world are meaningless
    // in the new one - see tick().
    void* lastWorld_ = nullptr;
    std::atomic<uint64_t> scanCount_{0};
    int writeIndex_ = 0;
};

}  // namespace sn2mm
