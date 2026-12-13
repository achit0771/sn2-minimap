#include "game/markers.h"

#include <cmath>
#include <cstring>

#include "offsets.h"
#include "util/log.h"
#include "util/symbols.h"

namespace sn2mm {

namespace {

// Rescan cadence. Twice a second is what PLAN.md asks for: the scan walks every
// actor in the world. A marker that appears 500 ms late is invisible next to the
// cost of doing this at 60 Hz.
constexpr uint64_t kScanIntervalMs = 500;

// Anything past this is dropped before it is even measured. The disc's widest
// zoom stop is 400 m (Config::rangeMetres), so scanning beyond that would only
// fill the array with bases that are off the edge at every zoom level - and the
// rim-clamping would then have to throw away points the player can never reach.
// Growing kZoomStopsMetres means growing this radius to match.
constexpr double kCullRadiusCm = 40000.0;  // 400 m

// A base is not one actor; it is dozens of BP_BaseModule_* pieces the player
// assembled. Drawing one dot per piece would bury the disc, so pieces closer
// than this to a cluster's seed are folded into it. A wreck is the same story:
// six interior pieces inside one hull.
constexpr double kClusterCm = 4000.0;  // 40 m
constexpr int kMaxClusters = 48;

// A Tadpole is two actors, not one: the hull itself and whichever chassis is
// docked to its rear hardpoint (Scout Ray / Haul / Seafrog). They touch, so the
// radius only has to cover the docking offset - using the base radius here would
// merge two Tadpoles parked either side of a wreck into a single dot. An
// undocked chassis lying on the seabed collapses into a locker-sized object, so
// if it sits near its hull it is the same parking spot anyway.
constexpr double kVehicleClusterCm = 1000.0;  // 10 m

// --- object graph layout ---------------------------------------------------
// Read off the shipped PDB (UWorld, ULevel, AActor, UObject, USceneComponent)
// and confirmed against live memory by tools/probe_marker_pick.py: the positions
// this reads for the player pawn match the mod's own coordinate readout.
constexpr uintptr_t kOffWorldLevels = 0x01C8;
constexpr uintptr_t kOffLevelActors = 0x00A0;
constexpr uintptr_t kOffObjectClass = 0x0010;  // UObject::ClassPrivate
constexpr uintptr_t kOffObjectName = 0x0018;   // UObject::NamePrivate (FName)
constexpr uintptr_t kOffActorRoot = 0x01C0;
constexpr uintptr_t kOffComponentToWorld = 0x0200;
// FTransform is large-world-coordinates here: FQuat<double> occupies 32 bytes,
// not 16, so the translation sits 0x20 past the struct start. Reading +0x10
// yields a denormal, not a slightly wrong position.
constexpr uintptr_t kOffTransformTranslation = 0x0020;

// TArray<T>: { T* Data; int32 Num; int32 Max; }
struct ArrayHeader {
    void** data;
    int32_t num;
    int32_t max;
};

// --- class name -> kind ----------------------------------------------------
// Every actor shares its class pointer, so the (expensive) name decode runs once
// per class rather than once per actor. A level has a few hundred distinct
// classes; the table is open-addressed with linear probing because a
// direct-mapped slot would thrash on a collision - two classes that hash alike
// would re-decode their name for every actor of both.
constexpr int kClassTableSlots = 2048;  // power of two, several times 360

struct ClassEntry {
    const void* cls = nullptr;  // null == empty slot
    int8_t kind = -1;
    // true for multi-part things: a base is dozens of modules, a wreck is six
    // interior pieces stacked on one another, a Tadpole is a hull plus its
    // chassis. Their positions are averaged into one dot instead of drawn
    // individually.
    bool cluster = false;
    double clusterCm = kClusterCm;
};

ClassEntry g_classTable[kClassTableSlots];
int g_classCount = 0;

void resetClassTable() {
    // Assignment rather than memset: ClassEntry carries default member
    // initialisers, so it is a non-trivial type and memcpy-ing zeroes over it
    // is exactly the sort of shortcut that stops being true when someone adds a
    // member with an invariant.
    for (ClassEntry& entry : g_classTable) {
        entry = ClassEntry{};
    }
    g_classCount = 0;
}

// Case-insensitive "does haystack contain needle", both ASCII. Blueprint class
// names are ASCII, so this avoids dragging in a locale-aware comparison.
bool containsCI(const wchar_t* hay, const char* needle) {
    if (hay == nullptr || needle == nullptr) {
        return false;
    }
    const size_t n = std::strlen(needle);
    if (n == 0) {
        return true;
    }
    for (const wchar_t* h = hay; *h != L'\0'; ++h) {
        size_t i = 0;
        while (i < n) {
            const wchar_t c = h[i];
            if (c == L'\0') {
                return false;
            }
            wchar_t lower = c;
            if (lower >= L'A' && lower <= L'Z') {
                lower = static_cast<wchar_t>(lower - L'A' + L'a');
            }
            if (lower != static_cast<wchar_t>(needle[i])) {
                break;
            }
            ++i;
        }
        if (i == n) {
            return true;
        }
    }
    return false;
}

bool containsAnyCI(const wchar_t* hay, const char* const* needles, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (containsCI(hay, needles[i])) {
            return true;
        }
    }
    return false;
}

// What a class name maps to. `kind < 0` means "not a marker".
struct ClassInfo {
    int8_t kind = -1;
    bool cluster = false;
    // Merge distance, in centimetres, for clustered kinds. Bases span dozens of
    // metres; a hull and its chassis span two. Carrying it per class keeps the
    // two apart without the scatter loop having to re-derive it from `kind`.
    double clusterCm = kClusterCm;
};

// Which of the three kinds an actor's class name represents, or -1 for "not a
// marker".
//
// The names come from the live world census, not from the PDB: the five UClasses
// the first version queried (UWEPingMarker, ASN2PossessableVehicle, ASN2Trident,
// ASN2SubmersibleActor, AUWESculpturalBaseActor) all resolve fine and all have
// zero instances, which is why the layer drew nothing for a whole session.
//
// Order matters: the positive rules run first, because BP_Beacon_Scannable_C
// contains "scannable" and would otherwise be filtered out.
ClassInfo classifyClassName(const wchar_t* name) {
    ClassInfo info;
    if (name == nullptr || *name == L'\0') {
        return info;
    }

    // Spawn points and managers place or own things; they are not things. A
    // manager also happens to sit near the origin, which would put a phantom dot
    // in the middle of the disc.
    if (containsCI(name, "playerstart") || containsCI(name, "manager")) {
        return info;
    }

    static const char* const kVehicle[] = {"tadpole", "trident", "submersible", "vehicle"};
    if (containsAnyCI(name, kVehicle, sizeof(kVehicle) / sizeof(kVehicle[0]))) {
        // BP_Tadpole_Fragment_01_C is a scannable hull piece lying on the
        // seabed, not a Tadpole. It is one substring away from being drawn as a
        // vehicle the player has never built.
        if (containsCI(name, "fragment")) {
            return info;
        }
        info.kind = static_cast<int8_t>(MarkerKind::Vehicle);
        // ASN2Tadpole is the hull; ASN2TadpoleChassis is the Scout Ray / Haul /
        // Seafrog rig docked to its rear. The game spawns them as two actors, so
        // without clustering one Tadpole draws two dots a few metres apart - or,
        // worse, the chassis dot drifts off with the hull when the pair docks.
        info.cluster = true;
        info.clusterCm = kVehicleClusterCm;
        return info;
    }

    static const char* const kBase[] = {"basemodule", "baseroom", "basehatch",
                                        "basecorridor"};
    if (containsAnyCI(name, kBase, sizeof(kBase) / sizeof(kBase[0]))) {
        // A scannable furniture piece inside a base (stool, chair, locker) is
        // placed on a module and inherits the naming; it is not structure.
        if (containsCI(name, "scannable")) {
            return info;
        }
        info.kind = static_cast<int8_t>(MarkerKind::Base);
        info.cluster = true;  // dozens of modules per base
        return info;
    }

    // Another player's character. The game has exactly one character class for
    // "a person in the world" (ASN2PlayerCharacter, under ASN2BaseCharacter), so
    // the local player matches this too - tick() drops the local pawn by
    // pointer before this kind is ever published. Matching on the class is still
    // right, because a teammate is not a special case of the class: it is the
    // same class and a different actor.
    static const char* const kCharacter[] = {"playercharacter", "basecharacter"};
    if (containsAnyCI(name, kCharacter, sizeof(kCharacter) / sizeof(kCharacter[0]))) {
        info.kind = static_cast<int8_t>(MarkerKind::Teammate);
        return info;
    }

    static const char* const kBeacon[] = {"beacon", "signal"};
    if (containsAnyCI(name, kBeacon, sizeof(kBeacon) / sizeof(kBeacon[0]))) {
        info.kind = static_cast<int8_t>(MarkerKind::Beacon);
        return info;
    }

    // Wrecks and named points of interest are what a player navigates to, which
    // is the same job a beacon does - so they share its kind and its colour.
    static const char* const kPoi[] = {"wreck", "poi_", "lifepod"};
    if (containsAnyCI(name, kPoi, sizeof(kPoi) / sizeof(kPoi[0]))) {
        // A wreck is six interior pieces stacked inside one hull; averaged into
        // one dot, they read as one wreck instead of six overlapping rings.
        if (containsCI(name, "wreck")) {
            info.kind = static_cast<int8_t>(MarkerKind::Beacon);
            info.cluster = true;
            return info;
        }
        // Inside a lifepod live a bed, a locker, a light, a fabricator and a
        // terminal. All carry "lifepod" in their name and all sit within a few
        // metres of the pod itself, so drawing them would bury the one dot that
        // matters under five that do not.
        if (containsCI(name, "lifepod") &&
            (containsCI(name, "locker") || containsCI(name, "lighting") ||
             containsCI(name, "fabricator") || containsCI(name, "terminal") ||
             containsCI(name, "bioBed") || containsCI(name, "wall"))) {
            return info;
        }
        info.kind = static_cast<int8_t>(MarkerKind::Beacon);
        return info;
    }

    return info;
}

float distanceMetres(const FVector& a, const FVector& origin) {
    const double dx = a.X - origin.X;
    const double dy = a.Y - origin.Y;
    const double dz = a.Z - origin.Z;
    return static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz) / 100.0);
}

bool insideRadius(const FVector& a, const FVector& origin, double radiusCm) {
    const double dx = a.X - origin.X;
    const double dy = a.Y - origin.Y;
    const double dz = a.Z - origin.Z;
    return dx * dx + dy * dy + dz * dz <= radiusCm * radiusCm;
}

// Base pieces and wreck pieces, accumulated before they become dots.
struct Cluster {
    int8_t kind = -1;
    // How far a piece may sit from the seed and still join. A base's modules
    // sprawl tens of metres; a hull and its chassis share a hardpoint. Keeping
    // the radius on the cluster (copied from the class that seeded it) means a
    // wreck's pieces use the wreck radius even when a base is closer.
    double radiusCm = kClusterCm;
    // The first piece's position. Clustering tests distance against this, never
    // against the running centroid: a centroid moves as pieces are added, so a
    // long wall of modules would slowly walk a cluster across the seabed and
    // swallow the next base.
    double seedX = 0.0, seedY = 0.0, seedZ = 0.0;
    double sumX = 0.0, sumY = 0.0, sumZ = 0.0;
    int count = 0;
};

}  // namespace

bool MarkerScanner::init(uintptr_t moduleBase) {
    base_ = moduleBase;

    // Neither of these has a loader symbol: one walks UObject->FName, the other
    // reads the FNameEntry's text, and both live in the engine's private
    // string machinery rather than in anything the loader needs to hook.
    getEntry_ = reinterpret_cast<FnGetEntry>(
        symbolAddress(moduleBase, rva::RVA_FName_GetEntry, nullptr));
    entryGetName_ = reinterpret_cast<FnEntryGetName>(
        symbolAddress(moduleBase, rva::RVA_FNameEntry_GetName, nullptr));

    ready_ = getEntry_ != nullptr && entryGetName_ != nullptr;
    if (!ready_) {
        SN2MM_ERROR("marker scanner disabled: %s%s", getEntry_ ? "" : "FName::GetEntry ",
                    entryGetName_ ? "" : "FNameEntry::GetName ");
    }
    return ready_;
}

int MarkerScanner::publish(Marker* out, int written, const FVector& location,
                           const FVector& origin, MarkerKind kind) {
    const float distance = distanceMetres(location, origin);

    if (written < kMaxMarkers) {
        Marker& m = out[written];
        m.location = location;
        m.distanceMetres = distance;
        m.kind = kind;
        return written + 1;
    }

    // Full: keep the nearest, not the first ones the level's array happened to
    // list. Array order is an implementation detail, so truncating on it would
    // drop a beacon 20 m away because forty bases 300 m away came first.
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
    // The count does not grow: something was replaced, not appended.
    return written;
}

void MarkerScanner::tick(void* world, const FVector& playerLocation, double heading,
                         uint64_t nowMs, const void* selfPawn) {
    // init() failing is survivable (dllmain keeps the disc), but it means the
    // name resolver is null - classifying would jump through it.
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
        // Class pointers belong to the world that was unloaded; a new world
        // constructs its own, and a stale pointer would be a use-after-free.
        resetClassTable();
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

    // Fill the slot that is not published, then flip. The writer owns
    // writeIndex_; the reader only ever re-reads published_.
    writeIndex_ = 1 - writeIndex_;
    Marker* out = markers_[writeIndex_];
    int total = 0;

    Cluster clusters[kMaxClusters];
    int clusterCount = 0;

    int seenActors = 0;
    int rawBeacons = 0;
    int rawBasePieces = 0;
    int rawVehicles = 0;
    int inRange = 0;

    wchar_t nameBuffer[256];

    // UWorld::Levels holds the persistent level plus every streamed level.
    const auto* levels = reinterpret_cast<const ArrayHeader*>(
        static_cast<const char*>(world) + kOffWorldLevels);
    const int32_t levelCount = levels->num;
    if (levelCount > 0 && levelCount < 4096 && levels->data != nullptr) {
        for (int32_t li = 0; li < levelCount; ++li) {
            const void* level = levels->data[li];
            if (level == nullptr) {
                continue;
            }
            const auto* actors = reinterpret_cast<const ArrayHeader*>(
                static_cast<const char*>(level) + kOffLevelActors);
            const int32_t actorCount = actors->num;
            if (actorCount <= 0 || actorCount > 500000 || actors->data == nullptr) {
                continue;
            }
            seenActors += actorCount;

            for (int32_t ai = 0; ai < actorCount; ++ai) {
                const auto* actorBytes = static_cast<const char*>(actors->data[ai]);
                if (actorBytes == nullptr) {
                    continue;
                }
                // The local player is an ASN2PlayerCharacter like any teammate,
                // so it has to be excluded by identity, not by class. Comparing
                // pointers costs nothing next to the name decode below, and it
                // has to happen before classification because the class table is
                // shared: "this class is a teammate" is true for the local pawn
                // as well.
                if (isLocalPlayerActor(actorBytes, selfPawn)) {
                    continue;
                }
                const void* cls =
                    *reinterpret_cast<const void* const*>(actorBytes + kOffObjectClass);
                if (cls == nullptr) {
                    continue;
                }

                // Classify once per class, not once per actor.
                const size_t home =
                    (reinterpret_cast<uintptr_t>(cls) >> 4) & (kClassTableSlots - 1);
                size_t slot = home;
                ClassInfo info;
                for (;;) {
                    ClassEntry& e = g_classTable[slot];
                    if (e.cls == cls) {
                        info.kind = e.kind;
                        info.cluster = e.cluster;
                        info.clusterCm = e.clusterCm;
                        break;
                    }
                    if (e.cls == nullptr) {
                        // First sighting of this class: decode its name now and
                        // remember the answer, including "not a marker", so the
                        // engine call happens once rather than once per actor.
                        //
                        // The name must come from the *class*, not the actor.
                        // An actor's own FName is an instance label
                        // ("BP_Beacon_Scannable_C_3"), which is close enough to
                        // look right in a log and wrong enough to break the
                        // table the moment an instance is renamed.
                        const uint32_t nameId =
                            *reinterpret_cast<const uint32_t*>(static_cast<const char*>(cls) +
                                                               kOffObjectName);
                        const void* nameEntry = getEntry_(nameId);
                        if (nameEntry != nullptr) {
                            nameBuffer[0] = L'\0';
                            entryGetName_(nameEntry, nameBuffer);
                            info = classifyClassName(nameBuffer);
                        }
                        e.cls = cls;
                        e.kind = info.kind;
                        e.cluster = info.cluster;
                        e.clusterCm = info.clusterCm;
                        ++g_classCount;
                        break;
                    }
                    if (++slot == static_cast<size_t>(kClassTableSlots)) {
                        slot = 0;
                    }
                }
                if (info.kind < 0) {
                    continue;
                }

                const void* root =
                    *reinterpret_cast<const void* const*>(actorBytes + kOffActorRoot);
                if (root == nullptr) {
                    continue;
                }
                const double* translation = reinterpret_cast<const double*>(
                    static_cast<const char*>(root) + kOffComponentToWorld +
                    kOffTransformTranslation);
                FVector location;
                location.X = translation[0];
                location.Y = translation[1];
                location.Z = translation[2];
                // A component that was never ticked holds garbage or a denormal;
                // either way it is not a place on the map, and it would poison
                // the distance culling for everything else.
                if (!(std::fabs(location.X) < 1.0e9) || !(std::fabs(location.Y) < 1.0e9) ||
                    !(std::fabs(location.Z) < 1.0e9)) {
                    continue;
                }

                if (info.kind == static_cast<int8_t>(MarkerKind::Base)) {
                    ++rawBasePieces;
                } else if (info.kind == static_cast<int8_t>(MarkerKind::Vehicle)) {
                    ++rawVehicles;
                } else {
                    ++rawBeacons;
                }

                if (!info.cluster) {
                    if (!insideRadius(location, playerLocation, kCullRadiusCm)) {
                        continue;
                    }
                    ++inRange;
                    total = publish(out, total, location, playerLocation,
                                    static_cast<MarkerKind>(info.kind));
                    continue;
                }

                // Multi-part thing: fold this piece into the cluster whose seed
                // it is nearest, or start a new one. Seeding on the first piece
                // keeps a cluster's identity stable as later pieces join.
                if (!insideRadius(location, playerLocation, kCullRadiusCm)) {
                    continue;
                }
                int target = -1;
                // Filled in from each candidate cluster: a 40 m base radius next
                // to a 10 m vehicle radius have to be tested separately, so the
                // bound is not one constant for the whole loop.
                double bestSq = 0.0;
                for (int c = 0; c < clusterCount; ++c) {
                    // A base and a wreck can be metres apart; without the kind
                    // check, a wreck's interior pieces would join the base next
                    // door and move its dot. Two Tadpoles parked side by side are
                    // the same hazard at a smaller scale.
                    if (clusters[c].kind != info.kind) {
                        continue;
                    }
                    const double dx = location.X - clusters[c].seedX;
                    const double dy = location.Y - clusters[c].seedY;
                    const double dz = location.Z - clusters[c].seedZ;
                    const double d2 = dx * dx + dy * dy + dz * dz;
                    const double limit = clusters[c].radiusCm * clusters[c].radiusCm;
                    if (d2 <= limit && (target < 0 || d2 < bestSq)) {
                        bestSq = d2;
                        target = c;
                    }
                }
                if (target < 0) {
                    if (clusterCount >= kMaxClusters) {
                        continue;
                    }
                    target = clusterCount++;
                    clusters[target] = Cluster{};
                    clusters[target].kind = info.kind;
                    clusters[target].radiusCm = info.clusterCm;
                    clusters[target].seedX = location.X;
                    clusters[target].seedY = location.Y;
                    clusters[target].seedZ = location.Z;
                }
                clusters[target].sumX += location.X;
                clusters[target].sumY += location.Y;
                clusters[target].sumZ += location.Z;
                ++clusters[target].count;
            }
        }
    }

    int baseClusters = 0;
    int vehicleClusters = 0;
    for (int c = 0; c < clusterCount; ++c) {
        if (clusters[c].count == 0) {
            continue;
        }
        if (clusters[c].kind == static_cast<int8_t>(MarkerKind::Base)) {
            ++baseClusters;
        } else if (clusters[c].kind == static_cast<int8_t>(MarkerKind::Vehicle)) {
            ++vehicleClusters;
        }
        FVector centre;
        centre.X = clusters[c].sumX / clusters[c].count;
        centre.Y = clusters[c].sumY / clusters[c].count;
        centre.Z = clusters[c].sumZ / clusters[c].count;
        // Individual pieces were radius-tested before joining, and the centroid
        // of in-range pieces is in range for any realistic base or wreck shape.
        ++inRange;
        total = publish(out, total, centre, playerLocation,
                        static_cast<MarkerKind>(clusters[c].kind));
    }

    origins_[writeIndex_] = playerLocation;
    headings_[writeIndex_] = heading;
    counts_[writeIndex_] = total;
    published_.store(writeIndex_, std::memory_order_release);

    const uint64_t n = scanCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    // Log the first scan and then one in twenty: enough to see the layer is
    // alive and to notice a world transition resetting it, without filling the
    // log at 2 Hz.
    //
    // `shown` vs `inRange` is the one line that separates the three ways this
    // layer can look empty: raw counters at 0 mean the class names are wrong,
    // inRange at 0 means the radius or the position read is wrong, and inRange
    // above shown means the array overflowed.
    if (n == 1 || n % 20 == 0) {
        SN2MM_INFO("marker scan #%llu: %d shown, %d in range within %.0f m "
                   "(actors=%d rawBeacons=%d basePieces=%d bases=%d rawVehicles=%d "
                   "vehicles=%d classes=%d)",
                   static_cast<unsigned long long>(n), total, inRange, kCullRadiusCm / 100.0,
                   seenActors, rawBeacons, rawBasePieces, baseClusters, rawVehicles,
                   vehicleClusters, g_classCount);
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
