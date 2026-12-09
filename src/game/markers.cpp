#include "game/markers.h"

#include <cmath>

#include "offsets.h"
#include "util/log.h"

namespace sn2mm {

namespace {

// Rescan cadence. Twice a second is what PLAN.md asks for: GetAllActorsOfClass
// walks every actor in the world and allocates, so it is affordable here and not
// affordable per frame. A marker that appears 500 ms late is invisible next to
// the cost of doing this at 60 Hz.
constexpr uint64_t kScanIntervalMs = 500;

// Anything past this is dropped before it is even measured. The disc covers
// Config::rangeMetres (150 m), so a scan radius with headroom over that is
// enough, and it keeps the array from filling with the whole map's bases.
constexpr double kCullRadiusCm = 40000.0;  // 400 m

// TArray<AActor*> is 16 bytes: { AActor** Data; int32 ArrayNum; int32 ArrayMax; }.
// Only Data and ArrayNum are read; Data is what has to go back to FMemory::Free.
struct ActorArray {
    void** data;
    int32_t num;
    int32_t max;
};

float distanceMetres(const FVector& a, const FVector& origin) {
    const double dx = a.X - origin.X;
    const double dy = a.Y - origin.Y;
    const double dz = a.Z - origin.Z;
    return static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz) / 100.0);
}

// Squared comparison: the whole point is to avoid a sqrt per actor, of which
// there can be thousands per scan.
bool insideRadius(const FVector& a, const FVector& origin, double radiusCm) {
    const double dx = a.X - origin.X;
    const double dy = a.Y - origin.Y;
    const double dz = a.Z - origin.Z;
    return dx * dx + dy * dy + dz * dz <= radiusCm * radiusCm;
}

}  // namespace

bool MarkerScanner::init(uintptr_t moduleBase) {
    base_ = moduleBase;

    classPingMarker_ =
        reinterpret_cast<FnClassAccessor>(moduleBase + rva::RVA_Class_AUWEPingMarker);
    classPossessableVehicle_ =
        reinterpret_cast<FnClassAccessor>(moduleBase + rva::RVA_Class_ASN2PossessableVehicle);
    classTrident_ = reinterpret_cast<FnClassAccessor>(moduleBase + rva::RVA_Class_ASN2Trident);
    classSubmersibleActor_ =
        reinterpret_cast<FnClassAccessor>(moduleBase + rva::RVA_Class_ASN2SubmersibleActor);
    classSculpturalBase_ =
        reinterpret_cast<FnClassAccessor>(moduleBase + rva::RVA_Class_AUWESculpturalBaseActor);

    getAllActorsOfClass_ = reinterpret_cast<FnGetAllActorsOfClass>(
        moduleBase + rva::RVA_GameplayStatics_GetAllActorsOfClass);
    free_ = reinterpret_cast<FnFree>(moduleBase + rva::RVA_FMemory_Free);
    getActorLocation_ =
        reinterpret_cast<FnGetActorLocation>(moduleBase + rva::RVA_Actor_GetActorLocation);

    ready_ = getAllActorsOfClass_ != nullptr && free_ != nullptr && getActorLocation_ != nullptr &&
             classPingMarker_ != nullptr && classPossessableVehicle_ != nullptr &&
             classTrident_ != nullptr && classSubmersibleActor_ != nullptr &&
             classSculpturalBase_ != nullptr;

    if (!ready_) {
        // Name the missing symbol rather than "init failed": the caller only
        // sees a false return, and the difference between "the game patched
        // GetAllActorsOfClass away" and "one class accessor moved" is the
        // difference between rewriting the scanner and editing one RVA.
        SN2MM_ERROR("marker scanner disabled: %s%s%s%s%s%s%s%s",
                    getAllActorsOfClass_ ? "" : "GetAllActorsOfClass ",
                    free_ ? "" : "FMemory::Free ",
                    getActorLocation_ ? "" : "GetActorLocation ",
                    classPingMarker_ ? "" : "AUWEPingMarker ",
                    classPossessableVehicle_ ? "" : "ASN2PossessableVehicle ",
                    classTrident_ ? "" : "ASN2Trident ",
                    classSubmersibleActor_ ? "" : "ASN2SubmersibleActor ",
                    classSculpturalBase_ ? "" : "AUWESculpturalBaseActor ");
    }
    return ready_;
}

bool MarkerScanner::resolveClasses() {
    // Each accessor constructs the UClass on its first call, so the first
    // invocation is expensive and later ones are a load. They run from tick(),
    // which is on the game thread - the only thread allowed to touch the object
    // system.
    //
    // A null result is not retried forever either: the pointer simply stays
    // null, gather() skips that class, and the rest of the layer keeps working.
    // Bailing out entirely because one subclass changed name would take the
    // beacons down with the vehicles.
    if (uclassPingMarker_ == nullptr) {
        uclassPingMarker_ = classPingMarker_();
    }
    if (uclassVehicle_ == nullptr) {
        // PossessableVehicle is the base of Tadpole and Submersible. Trident and
        // SubmersibleActor are separate class roots, so they get their own
        // queries rather than being assumed to derive from it.
        uclassVehicle_ = classPossessableVehicle_();
    }
    if (uclassTrident_ == nullptr) {
        uclassTrident_ = classTrident_();
    }
    if (uclassSubmersibleActor_ == nullptr) {
        uclassSubmersibleActor_ = classSubmersibleActor_();
    }
    if (uclassBase_ == nullptr) {
        uclassBase_ = classSculpturalBase_();
    }

    const bool any = uclassPingMarker_ != nullptr || uclassVehicle_ != nullptr ||
                     uclassTrident_ != nullptr || uclassSubmersibleActor_ != nullptr ||
                     uclassBase_ != nullptr;
    if (any && !loggedClasses_) {
        loggedClasses_ = true;
        // Log the resolved pointers once. If a future patch changes which of
        // these construct, this line is what shows it.
        SN2MM_INFO("marker classes: ping=%p vehicle=%p trident=%p sub=%p base=%p",
                   uclassPingMarker_, uclassVehicle_, uclassTrident_, uclassSubmersibleActor_,
                   uclassBase_);
    }
    return any;
}

int MarkerScanner::gather(void* world, void* uclass, MarkerKind kind, const FVector& origin,
                          Marker* out, int room) {
    if (room <= 0 || uclass == nullptr || out == nullptr) {
        return 0;
    }

    ActorArray actors{};
    // The engine fills the array; we own the buffer afterwards.
    getAllActorsOfClass_(world, uclass, &actors);

    int written = 0;
    if (actors.data != nullptr && actors.num > 0) {
        for (int32_t i = 0; i < actors.num; ++i) {
            void* actor = actors.data[i];
            if (actor == nullptr) {
                continue;
            }
            FVector location;
            getActorLocation_(actor, &location);
            if (!insideRadius(location, origin, kCullRadiusCm)) {
                continue;
            }
            const float distance = distanceMetres(location, origin);

            if (written < room) {
                Marker& m = out[written];
                m.location = location;
                m.distanceMetres = distance;
                m.kind = kind;
                ++written;
                continue;
            }

            // Full: keep the nearest, not the first ones the engine happened to
            // hand back. Actor order is an implementation detail of the engine's
            // index, so truncating on it would drop a beacon 20 m away because
            // forty bases 300 m away were returned first. Replacing the furthest
            // entry costs a linear scan over at most kMaxMarkers slots, which at
            // two scans a second is nothing, and it makes the capacity limit mean
            // what the plan says it means.
            int worst = 0;
            for (int j = 1; j < written; ++j) {
                if (out[j].distanceMetres > out[worst].distanceMetres) {
                    worst = j;
                }
            }
            if (distance < out[worst].distanceMetres) {
                out[worst].location = location;
                out[worst].distanceMetres = distance;
                out[worst].kind = kind;
            }
        }
    }

    // Hand the buffer straight back to the engine's allocator. `delete` here
    // would corrupt the heap rather than merely leak: TArray's default
    // allocator is FMemory, not the CRT.
    if (actors.data != nullptr) {
        free_(actors.data);
    }
    return written;
}

void MarkerScanner::tick(void* world, const FVector& playerLocation, double heading,
                         uint64_t nowMs) {
    // init() failing is survivable (dllmain keeps the disc), but it means the
    // function pointers are null - scanning would jump through them.
    if (!ready_ || world == nullptr) {
        return;
    }

    // A level transition swaps GWorld and drops the player at the origin with an
    // identity forward vector. Markers scanned in the old world are not wrong
    // "by a little" — they are measured from a point that no longer means
    // anything, so they would all land in plausible-looking nonsense positions.
    // Clearing on the transition, not on the next tick where the player goes
    // invalid, is what makes the stale frame impossible rather than unlikely.
    if (world != lastWorld_) {
        if (lastWorld_ != nullptr) {
            SN2MM_INFO("marker layer cleared: world changed");
        }
        lastWorld_ = world;
        // Same double-buffer discipline as a scan: never write the slot the
        // render thread may be reading. Flip first, blank the new slot, publish.
        writeIndex_ = 1 - writeIndex_;
        counts_[writeIndex_] = 0;
        published_.store(writeIndex_, std::memory_order_release);
        // The next scan should run immediately, not wait out the leftover
        // interval from the previous world.
        lastScanMs_ = 0;
    }

    // Rollover-safe: uint64 subtraction, and the first call has nowMs - 0 which
    // is far past the interval, so the first scan always runs.
    if (nowMs - lastScanMs_ < kScanIntervalMs) {
        return;
    }
    lastScanMs_ = nowMs;

    if (!resolveClasses()) {
        static bool loggedFailure = false;
        if (!loggedFailure) {
            loggedFailure = true;
            SN2MM_WARN("marker class accessors returned null; marker layer stays empty");
        }
        return;
    }

    // Fill the slot that is not published, then flip. The writer owns
    // writeIndex_; the reader only ever re-reads published_.
    writeIndex_ = 1 - writeIndex_;
    Marker* out = markers_[writeIndex_];
    int total = 0;

    // Order matters when the array overflows: beacons first because they are
    // what a player navigates to, bases next, vehicles last. A Tadpole you left
    // outside the airlock is the least useful thing to spend a slot on.
    total += gather(world, uclassPingMarker_, MarkerKind::Beacon, playerLocation, out + total,
                    kMaxMarkers - total);
    if (total < kMaxMarkers) {
        total += gather(world, uclassBase_, MarkerKind::Base, playerLocation, out + total,
                        kMaxMarkers - total);
    }
    if (total < kMaxMarkers) {
        total += gather(world, uclassVehicle_, MarkerKind::Vehicle, playerLocation, out + total,
                        kMaxMarkers - total);
    }
    if (total < kMaxMarkers) {
        total += gather(world, uclassTrident_, MarkerKind::Vehicle, playerLocation, out + total,
                        kMaxMarkers - total);
    }
    if (total < kMaxMarkers) {
        total += gather(world, uclassSubmersibleActor_, MarkerKind::Vehicle, playerLocation,
                        out + total, kMaxMarkers - total);
    }

    origins_[writeIndex_] = playerLocation;
    headings_[writeIndex_] = heading;
    counts_[writeIndex_] = total;
    published_.store(writeIndex_, std::memory_order_release);

    const uint64_t n = scanCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    // Log the first scan and then one in twenty: enough to see the layer is
    // alive and to notice a world transition resetting it, without filling the
    // log at 2 Hz.
    if (n == 1 || n % 20 == 0) {
        SN2MM_INFO("marker scan #%llu: %d within %.0f m", static_cast<unsigned long long>(n),
                   total, kCullRadiusCm / 100.0);
    }
}

MarkerSnapshot MarkerScanner::snapshot() const {
    MarkerSnapshot out;
    const int index = published_.load(std::memory_order_acquire);
    if (index < 0) {
        return out;  // never scanned: count stays 0, markers stays null
    }
    out.markers = markers_[index];
    out.count = counts_[index];
    out.origin = origins_[index];
    out.heading = headings_[index];
    out.sequence = scanCount_.load(std::memory_order_relaxed);
    return out;
}

}  // namespace sn2mm
