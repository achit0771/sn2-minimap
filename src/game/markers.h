// markers.h - finds the beacons, vehicles and bases worth putting on the disc.
//
// The engine side of this is one call: UGameplayStatics::GetAllActorsOfClass.
// It is a static function returning void, and it fills a TArray<AActor*> the
// caller owns. Both facts were read off the shipped binary rather than assumed -
// see NOTES.md, "标记层：为什么是 GetAllActorsOfClass 而不是 GUObjectArray".
//
// Scanning is deliberately *not* per frame. GetAllActorsOfClass walks every
// actor in the world and allocates an array, which is affordable twice a second
// and not affordable at 60 Hz. The render thread therefore reads a snapshot the
// game thread publishes, never the engine.
#pragma once

#include <atomic>
#include <cstdint>

#include "game/types.h"

namespace sn2mm {

enum class MarkerKind : uint8_t {
    Beacon = 0,   // AUWEPingMarker - beacons, signals, anything that pings
    Vehicle = 1,  // Tadpole / Trident / submersibles
    Base = 2,     // AUWESculpturalBaseActor - one actor per player base
};

constexpr int kMarkerKindCount = 3;

// Fixed capacity: a snapshot is published as one unit, so it has to have a
// compile-time size. The disc only covers 150 m; anything near that is far more
// than 96 points, and the scan drops the furthest when it overflows.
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
    // from the game thread; the class accessors it calls construct engine
    // objects on first use.
    void tick(void* world, const FVector& playerLocation, double heading, uint64_t nowMs);

    // The most recently published scan. Before the first one completes,
    // count == 0 and markers == nullptr. Safe from the render thread: the game
    // thread writes the other buffer, so the one being read is never mutated.
    MarkerSnapshot snapshot() const;

private:
    bool resolveClasses();

    // Appends every actor of `uclass` inside the cull radius, writing into
    // `out` at `*written`. Returns how many were added.
    int gather(void* world, void* uclass, MarkerKind kind, const FVector& origin, Marker* out,
               int room);

    uintptr_t base_ = 0;
    // init() succeeded: every function pointer is non-null. tick() checks this
    // before calling through them, because dllmain deliberately keeps running
    // with the disc when the scanner cannot start.
    bool ready_ = false;

    using FnClassAccessor = void* (*)();
    using FnGetAllActorsOfClass = void (*)(const void* worldContext, const void* uclass,
                                           void* outArray);
    using FnFree = void (*)(void* ptr);
    using FnGetActorLocation = void (*)(const void* self, FVector* out);

    FnClassAccessor classPingMarker_ = nullptr;
    FnClassAccessor classPossessableVehicle_ = nullptr;
    FnClassAccessor classTrident_ = nullptr;
    FnClassAccessor classSubmersibleActor_ = nullptr;
    FnClassAccessor classSculpturalBase_ = nullptr;
    FnGetAllActorsOfClass getAllActorsOfClass_ = nullptr;
    FnFree free_ = nullptr;
    FnGetActorLocation getActorLocation_ = nullptr;

    // Resolved UClass pointers, cached after the first successful call. The
    // accessors are idempotent but not free, and the classes do not change.
    void* uclassPingMarker_ = nullptr;
    void* uclassVehicle_ = nullptr;
    void* uclassTrident_ = nullptr;
    void* uclassSubmersibleActor_ = nullptr;
    void* uclassBase_ = nullptr;
    bool loggedClasses_ = false;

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
