#include "game/terrain.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// For QueryPerformanceCounter only. Lean and NOMINMAX because this file is
// compiled alongside <algorithm>-style code that must not meet the min/max
// macros.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "offsets.h"
#include "util/log.h"
#include "util/symbols.h"

namespace sn2mm {

namespace {

// --- object graph layout ---------------------------------------------------
// The same offsets markers.cpp reads off the shipped PDB, repeated here on
// purpose: see the header on why the two features do not share a table.
constexpr uintptr_t kOffWorldLevels = 0x01C8;
constexpr uintptr_t kOffLevelActors = 0x00A0;
constexpr uintptr_t kOffObjectClass = 0x0010;
constexpr uintptr_t kOffObjectName = 0x0018;
constexpr uintptr_t kOffActorRoot = 0x01C0;
constexpr uintptr_t kOffComponentToWorld = 0x0200;
constexpr uintptr_t kOffTransformTranslation = 0x0020;
// ALandscapeProxy::LandscapeComponents, from the PDB.
constexpr uintptr_t kOffLandscapeComponents = 0x04D8;
// The ULandscapeInfo pointer GetHeightAtLocation dereferences first. The PDB
// does not name it (it sits in the 107 unparsed fields of ALandscapeProxy), but
// the disassembly at rva 0x03985520 is unambiguous:
//     mov rax, [rcx+0x2e8] ; add rcx, 0x2e8 ; call [rax+0x18]
constexpr uintptr_t kOffLandscapeInfo = 0x02E8;

// EHeightfieldSource::Complex. Simple (1) answers "not set" at every point in
// this build: the Test-configuration landscape never builds the simple collision
// heightfield. Editor (3) reads the editor-only data, which is not shipped.
constexpr int kHeightfieldComplex = 2;

// TOptional<float>: value then the flag, padded to the 8 bytes the ABI passes.
// Note this is NOT a C++ TOptional - it is the trivially-copyable layout the
// engine's own code happens to use, which is why it can be filled by a plain
// call into a buffer.
struct OptionalFloat {
    float value = 0.0f;
    uint8_t isSet = 0;
    uint8_t pad[3] = {};
};

struct ArrayHeader {
    void** data;
    int32_t num;
    int32_t max;
};

// A landscape actor worth asking. `parent` marks the root ALandscape (as opposed
// to a streamed ALandscapeStreamingProxy) - only the root carries the landscape
// transform that the returned heights are expressed in.
bool equalsCI(const wchar_t* a, const wchar_t* b) {
    if (a == nullptr || b == nullptr) {
        return false;
    }
    for (; *a != L'\0' && *b != L'\0'; ++a, ++b) {
        wchar_t ca = *a;
        wchar_t cb = *b;
        if (ca >= L'A' && ca <= L'Z') ca = static_cast<wchar_t>(ca - L'A' + L'a');
        if (cb >= L'A' && cb <= L'Z') cb = static_cast<wchar_t>(cb - L'A' + L'a');
        if (ca != cb) {
            return false;
        }
    }
    return *a == *b;
}

// Is [address, address + bytes) committed and readable right now?
//
// This is the guard that keeps the terrain layer from crashing the game. It is
// not defensive programming for its own sake: the query it protects dereferences
// an engine-internal pointer without a null test (see kOffLandscapeInfo), and in
// a streamed world that pointer is transient. VirtualQuery asks the kernel what
// the page actually is, which is the only answer that cannot go stale between
// the check and the call.
bool readableRange(const void* address, size_t bytes) {
    if (address == nullptr || bytes == 0) {
        return false;
    }
    MEMORY_BASIC_INFORMATION info;
    std::memset(&info, 0, sizeof(info));
    if (VirtualQuery(address, &info, sizeof(info)) == 0) {
        return false;
    }
    if (info.State != MEM_COMMIT) {
        return false;
    }
    if ((info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
        return false;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(address);
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    return start + bytes <= regionEnd;
}

// Capture what this actor is, if it is a landscape proxy the height query can
// be pointed at at all.
//
// The first version of this check only asked "is the memory readable", and that
// was not enough: it took the game down. The query dereferences the interface
// subobject at +0x2E8 and calls through its vtable at +0x18
// (ILandscapeSplineInterface::GetLandscapeInfo), and a *freed* proxy whose slot
// was reused still had readable pages there - so every check passed and the call
// landed on a pure virtual:
//
//     Error: Pure virtual not implemented (ILandscapeSplineInterface::GetLandscapeInfo)
//     [Callstack] ILandscapeSplineInterface::GetLandscapeInfo()  ILandscapeSplineInterface.h:24
//     [Callstack] ALandscapeProxy::GetHeightAtLocation()         LandscapeCollision.cpp:2631
//     [Callstack] sn2-minimap.dll!UnknownFunction
//     [Callstack] UGameEngine::Tick()
//
// Readability cannot tell a live proxy from a recycled address; identity can.
// So the two vtable words are recorded here and compared before every call. A
// UObject's first word is its vtable, and no allocation of a different class
// reproduces it, so a reused slot fails the comparison instead of being called.
bool captureProxy(const void* actor, ProxyActor* out) {
    if (out == nullptr || !readableRange(actor, kOffLandscapeComponents + sizeof(ArrayHeader))) {
        return false;
    }
    const auto* bytes = static_cast<const char*>(actor);
    const auto* comps =
        reinterpret_cast<const ArrayHeader*>(bytes + kOffLandscapeComponents);
    if (comps->num <= 0 || comps->data == nullptr) {
        return false;
    }
    // The interface subobject itself: its vptr is the word at +0x2E8, and the
    // `this` the query passes is the address of that word.
    if (!readableRange(bytes + kOffLandscapeInfo, sizeof(void*))) {
        return false;
    }
    const void* splineVtable =
        *reinterpret_cast<const void* const*>(bytes + kOffLandscapeInfo);
    if (!readableRange(splineVtable, 0x20)) {
        return false;
    }
    out->ptr = const_cast<void*>(actor);
    out->vtable = *reinterpret_cast<void* const*>(bytes);
    out->splineVtable = const_cast<void*>(splineVtable);
    return out->vtable != nullptr;
}
// Is this captured proxy still the same object it was when captured?
//
// Called immediately before every height query, on the game thread, inside the
// same Tick that would perform any destruction - so nothing can be freed between
// this check and the call. What it must catch is the state that outlives a tick:
// the region streamed out, the proxy was released, and the address now belongs to
// something else.
bool proxyStillValid(ProxyActor& proxy, uint64_t tickSeq) {
    if (proxy.checkedTick == tickSeq) {
        return proxy.ptr != nullptr;
    }
    proxy.checkedTick = tickSeq;
    const void* actor = proxy.ptr;
    if (actor == nullptr || !readableRange(actor, kOffLandscapeComponents + sizeof(ArrayHeader))) {
        return false;
    }
    const auto* bytes = static_cast<const char*>(actor);
    // Identity first, and it is the whole point: the same address holding a
    // different vtable is a different object, whatever its memory looks like.
    if (*reinterpret_cast<void* const*>(bytes) != proxy.vtable) {
        return false;
    }
    if (!readableRange(bytes + kOffLandscapeInfo, sizeof(void*))) {
        return false;
    }
    if (*reinterpret_cast<void* const*>(bytes + kOffLandscapeInfo) != proxy.splineVtable) {
        return false;
    }
    const auto* comps =
        reinterpret_cast<const ArrayHeader*>(bytes + kOffLandscapeComponents);
    return comps->num > 0 && comps->data != nullptr;
}

// Is this class name one of the two landscape proxy classes this build ships?
//
// The broad "contains landscape" test was wrong: the level also holds
// BP_LandscapeTexturePatch_ConnectiveBasin_C, whose +0x04D8 is not a component
// array at all. Reading it as one produced a plausible-looking count and then
// handed a garbage pointer to a function that dereferences its argument without
// checking. Only these two exact names carry the ALandscapeProxy layout.
bool isLandscapeProxyClass(const wchar_t* name) {
    return equalsCI(name, L"Landscape") || equalsCI(name, L"LandscapeStreamingProxy");
}

// Distance-from-the-player order for the fill: ring r is the square of cells
// whose Chebyshev distance from the centre is exactly r. Filling nearest-first
// means a partially filled grid still shows the seabed the player is actually
// looking at, instead of the top-left corner of a box.
int ringCellCount(int r) { return r == 0 ? 1 : 8 * r; }

void ringCellAt(int r, int index, int* di, int* dj) {
    if (r == 0) {
        *di = 0;
        *dj = 0;
        return;
    }
    const int side = 2 * r;
    // Walk the square clockwise from the top edge's left end.
    if (index < side) {
        *di = -r + index;
        *dj = -r;
        return;
    }
    index -= side;
    if (index < side) {
        *di = r;
        *dj = -r + index;
        return;
    }
    index -= side;
    if (index < side) {
        *di = r - index;
        *dj = r;
        return;
    }
    index -= side;
    *di = -r;
    *dj = r - index;
}

// The cache slot a world cell occupies. The mask wraps the cell index, so the
// cache holds the most recently touched cell for each slot - which is exactly
// what a window that follows the player needs.
int slotOf(int64_t gx, int64_t gy) {
    return ((static_cast<int>(gy) & (kTerrainCells - 1)) * kTerrainCells) +
           (static_cast<int>(gx) & (kTerrainCells - 1));
}

// Identifies which world cell a slot currently holds. Packing both cell
// coordinates into one integer means a collision is caught by a single compare,
// and - unlike a sentinel height - a genuine height of 0 is not mistaken for
// "empty".
int64_t tagOf(int64_t gx, int64_t gy) { return (gx << 32) ^ (gy & 0xFFFFFFFFLL); }

// Microseconds since `start`. QPC is the only clock on Windows with enough
// resolution to time a sub-millisecond slice; GetTickCount64's ~15 ms tick made
// every measurement read as zero.
double elapsedUs(const LARGE_INTEGER& start) {
    LARGE_INTEGER now;
    LARGE_INTEGER freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    if (freq.QuadPart <= 0) {
        return 0.0;
    }
    return static_cast<double>(now.QuadPart - start.QuadPart) * 1000000.0 /
           static_cast<double>(freq.QuadPart);
}

}  // namespace

bool TerrainSampler::init(uintptr_t moduleBase) {
    base_ = moduleBase;

    getEntry_ = reinterpret_cast<FnGetEntry>(
        symbolAddress(moduleBase, rva::RVA_FName_GetEntry, nullptr));
    entryGetName_ = reinterpret_cast<FnEntryGetName>(
        symbolAddress(moduleBase, rva::RVA_FNameEntry_GetName, nullptr));
    getHeight_ = reinterpret_cast<FnGetHeightAtLocation>(
        symbolAddress(moduleBase, rva::RVA_LandscapeProxy_GetHeightAtLocation, nullptr));

    ready_ = getEntry_ != nullptr && entryGetName_ != nullptr && getHeight_ != nullptr;
    if (!ready_) {
        SN2MM_ERROR("terrain sampler disabled: missing name resolver or "
                    "ALandscapeProxy::GetHeightAtLocation (rva 0x%llX)",
                    static_cast<unsigned long long>(
                        rva::RVA_LandscapeProxy_GetHeightAtLocation));
    }
    return ready_;
}

#ifndef SN2MM_TEST_TERRAIN
bool TerrainSampler::discoverLandscapes(void* world, const FVector& playerLocation, bool verbose) {
    for (int g = 0; g < groupCount_; ++g) {
        groups_[g] = ProxyGroup{};
    }
    groupCount_ = 0;
    lastGoodGroup_ = 0;

    if (world == nullptr) {
        return false;
    }
    const auto* levels = reinterpret_cast<const ArrayHeader*>(
        static_cast<const char*>(world) + kOffWorldLevels);
    if (levels->data == nullptr || levels->num <= 0 || levels->num > 4096) {
        return false;
    }

    wchar_t nameBuffer[256];

    for (int32_t li = 0; li < levels->num; ++li) {
        const void* level = levels->data[li];
        if (level == nullptr) {
            continue;
        }
        const auto* actors = reinterpret_cast<const ArrayHeader*>(
            static_cast<const char*>(level) + kOffLevelActors);
        if (actors->data == nullptr || actors->num <= 0 || actors->num > 500000) {
            continue;
        }
        for (int32_t ai = 0; ai < actors->num; ++ai) {
            const auto* actorBytes = static_cast<const char*>(actors->data[ai]);
            if (actorBytes == nullptr) {
                continue;
            }
            const void* cls =
                *reinterpret_cast<const void* const*>(actorBytes + kOffObjectClass);
            if (cls == nullptr) {
                continue;
            }
            // Class identity is stable for the life of the process, so the
            // name lookup is memoised. Without it this pass resolves an FName for
            // every one of the level's ~19k actors on every tick, which is most
            // of the cost of making discovery safe to run that often.
            bool isProxy = false;
            if (classCache_.lookup(cls, &isProxy)) {
                if (!isProxy) {
                    continue;
                }
            } else {
                const uint32_t nameId = *reinterpret_cast<const uint32_t*>(
                    static_cast<const char*>(cls) + kOffObjectName);
                const void* entry = getEntry_(nameId);
                if (entry == nullptr) {
                    continue;
                }
                nameBuffer[0] = L'\0';
                entryGetName_(entry, nameBuffer);
                isProxy = isLandscapeProxyClass(nameBuffer);
                classCache_.store(cls, isProxy);
                if (!isProxy) {
                    continue;
                }
            }
            // A proxy whose info pointer is gone would take the game down with
            // it: GetHeightAtLocation calls through it at +0x18 with no null
            // test. The streamed proxies are routinely in exactly that state
            // while their region loads, so the check is not optional - and it
            // has to capture identity, not just readability.
            ProxyActor proxy;
            if (!captureProxy(actorBytes, &proxy)) {
                continue;
            }
            const int32_t comps =
                *reinterpret_cast<const int32_t*>(actorBytes + kOffLandscapeComponents + 8);
            if (comps <= 0) {
                // The field behind the component array reports -1 for proxies
                // that are still mid-load in this world. Nothing can be sampled
                // through a heightfield with no components, and the value also
                // has to be positive to key a family.
                continue;
            }
            int g = -1;
            for (int i = 0; i < groupCount_; ++i) {
                if (groups_[i].comps == comps) {
                    g = i;
                    break;
                }
            }
            if (g < 0) {
                if (groupCount_ >= kMaxGroups) {
                    continue;
                }
                g = groupCount_++;
                groups_[g].comps = comps;
            }
            if (groups_[g].count < kMaxProxiesPerGroup) {
                groups_[g].actors[groups_[g].count++] = proxy;
            }
        }
    }

    int members = 0;
    for (int g = 0; g < groupCount_; ++g) {
        members += groups_[g].count;
    }
    if (members == 0) {
        return false;
    }

    // Report each family and what it answers at the player. The split is
    // invisible from inside the game and it is exactly what explains an outer
    // ring with no heights, so both halves belong in the log. Only on the
    // (rare) verbose call: discovery runs once per sampling tick now, and the
    // report costs one height query per family.
    if (!verbose) {
        return true;
    }
    FVector here;
    here.X = playerLocation.X;
    here.Y = playerLocation.Y;
    here.Z = 0.0;
    for (int g = 0; g < groupCount_; ++g) {
        OptionalFloat answer;
        if (groups_[g].count <= 0 || !proxyStillValid(groups_[g].actors[0], verifyEpoch_)) {
            SN2MM_INFO("terrain group %d: %d prox%s, comps=%d, unreadable at the player", g,
                       groups_[g].count, groups_[g].count == 1 ? "y" : "ies",
                       groups_[g].comps);
            continue;
        }
        getHeight_(groups_[g].actors[0].ptr, &answer, &here, kHeightfieldComplex);
        if (answer.isSet != 0) {
            SN2MM_INFO("terrain group %d: %d prox%s, comps=%d, %.1f m at the player", g,
                       groups_[g].count, groups_[g].count == 1 ? "y" : "ies",
                       groups_[g].comps, static_cast<double>(answer.value) / 100.0);
        } else {
            SN2MM_INFO("terrain group %d: %d prox%s, comps=%d, no answer at the player", g,
                       groups_[g].count, groups_[g].count == 1 ? "y" : "ies",
                       groups_[g].comps);
        }
    }
    return true;
}

float TerrainSampler::sampleWorld(double xCm, double yCm) {
    if (groupCount_ <= 0 || getHeight_ == nullptr) {
        return std::nanf("");
    }

    FVector location;
    location.X = xCm;
    location.Y = yCm;
    location.Z = 0.0;

    // Ask every family and keep the highest surface: a top-down map shows the
    // topmost floor. The families here are disjoint in coverage rather than
    // duplicates - the one-component family stops answering about 260 m from
    // the player and the four-component one starts answering where it stops -
    // so a single family cannot fill the wide zoom. The group that answered last
    // is tried first because a run of cells usually lands in the same one.
    double best = 0.0;
    bool have = false;
    for (int n = 0; n < groupCount_; ++n) {
        const int g = (lastGoodGroup_ + n) % groupCount_;
        ProxyGroup& group = groups_[g];
        for (int i = 0; i < group.count; ++i) {
            // The streamed proxies unload as the player leaves their region, and
            // an unloaded one has already released the interface object that
            // GetHeightAtLocation calls through at +0x18 without a null test.
            // Skipping the call is the only safe option; the dead slot is dropped
            // and the per-tick rediscovery drops it from the list for good.
            // proxyStillValid compares identity (vtable words), not just
            // readability - see the crash note on captureProxy.
            if (!proxyStillValid(group.actors[i], verifyEpoch_)) {
                group.actors[i] = group.actors[group.count - 1];
                --group.count;
                --i;
                continue;
            }
            OptionalFloat result;
            getHeight_(group.actors[i].ptr, &result, &location, kHeightfieldComplex);
            if (result.isSet != 0) {
                const double z = static_cast<double>(result.value);
                if (std::fabs(z) < 1.0e9 && (!have || z > best)) {
                    best = z;
                    have = true;
                    lastGoodGroup_ = g;
                }
                break;  // this family answered; its other members would agree
            }
        }
    }
    if (!have) {
        return std::nanf("");  // no loaded landscape covers this point
    }
    return static_cast<float>(best);
}

#endif  // SN2MM_TEST_TERRAIN

float TerrainSampler::sampleCell(int64_t gx, int64_t gy) {
    const float height = sampleWorld((static_cast<double>(gx) + 0.5) * kTerrainCellCm,
                                     (static_cast<double>(gy) + 0.5) * kTerrainCellCm);
    ++samples_;
    if (std::isnan(height)) ++misses_;
    const int slot = slotOf(gx, gy);
    cache_[slot] = height;
    tags_[slot] = tagOf(gx, gy);
    return height;
}

// Look in the cache before doing any landscape discovery. Leave the cursor at
// a hole until the caller has a valid proxy list and can spend a query on it.
// Include the neighbours used by bilinear interpolation and cell alignment.
bool TerrainSampler::nextHole(int64_t cx, int64_t cy, int64_t& gx, int64_t& gy) {
    auto& r = repair_;
    while (r.ring <= r.radius) {
        while (r.column < ringCellCount(r.ring)) {
            int dx, dy;
            ringCellAt(r.ring, r.column, &dx, &dy);
            if (dx * dx + dy * dy <= r.radius * r.radius) {
                gx = cx + dx;
                gy = cy + dy;
                const int slot = slotOf(gx, gy);
                if (tags_[slot] != tagOf(gx, gy) || std::isnan(cache_[slot])) return true;
            }
            ++r.column;
        }
        ++r.ring;
        r.column = 0;
    }
    return false;
}

void TerrainSampler::finishRepair(uint64_t nowMs, int radiusMetres) {
    if (repair_.recovered > 0) {
        SN2MM_INFO("terrain repair: radius=%dm recovered=%d/%d", radiusMetres, repair_.recovered,
                   repair_.probes);
    }
    const int radius = repair_.radius;
    repair_ = {};
    repair_.radius = radius;
    repair_.dueMs = nowMs + 1000;
}

void TerrainSampler::tick(void* world, const FVector& playerLocation, uint64_t nowMs,
                          int radiusMetres) {
    if (!ready_ || world == nullptr) {
        return;
    }

    // New verification epoch: every proxy re-proves its identity once this tick,
    // and every sample after that reuses the answer.
    ++verifyEpoch_;
    // A new world invalidates both the terrain samples and proxy class cache.
    const bool changedWorld = world != lastWorld_;
    if (changedWorld) {
        if (lastWorld_ != nullptr) {
            SN2MM_INFO("terrain grid cleared: world changed");
        }
        lastWorld_ = world;
        std::memset(tags_, 0, sizeof(tags_));
        // Only slot 0 can ever represent tag 0. A reset must not publish a
        // fictitious sea-level sample there or preserve a previous world.
        cache_[0] = std::nanf("");
        retry_ = {};
        repair_ = {};
        haveHeights_ = false;
        classCache_ = {};
        budget_ = 64;
        lastPublishMs_ = 0;
        pendingPublish_ = false;
        nextDiscoveryMs_ = 0;
        cursorCol_ = 0;
        windowHalf_ = 0;
        ringProbed_ = 0;
        ringMissed_ = 0;
        fillExhausted_ = false;
        samples_ = 0;
        misses_ = 0;
        // Blank the published view so the renderer cannot draw the previous
        // world's seabed under the new one.
        writeIndex_ = 1 - writeIndex_;
        for (int i = 0; i < kTerrainCells * kTerrainCells; ++i) {
            view_[writeIndex_][i] = std::nanf("");
        }
        origins_[writeIndex_][0] = playerLocation.X;
        origins_[writeIndex_][1] = playerLocation.Y;
        published_.store(writeIndex_, std::memory_order_release);
    }

    // The player's cell, and the world coordinate of the cell grid's origin.
    // Cell (0, 0) of the cache is pinned to the player's current cell, so the
    // cache window follows the player by whole cells and never has to be
    // rebuilt.
    const int64_t playerCellX =
        static_cast<int64_t>(std::floor(playerLocation.X / kTerrainCellCm));
    const int64_t playerCellY =
        static_cast<int64_t>(std::floor(playerLocation.Y / kTerrainCellCm));

    const bool moved = changedWorld || publishedCellX_ != playerCellX ||
                       publishedCellY_ != playerCellY;
    const int centre = slotOf(playerCellX, playerCellY);
    const auto centreTag = tagOf(playerCellX, playerCellY);
    const bool missingCentre = tags_[centre] != centreTag || std::isnan(cache_[centre]);
    const bool stopped = fillExhausted_ || windowHalf_ >= kTerrainHalf;
    bool recovered = false;
    const bool retryCentre = retry_.due(nowMs, stopped && !moved, missingCentre);

    // The original walk populates the wider cache. Its early stop and its
    // cached NaNs must never suppress a later pass over the visible area.
    const int cellsToRim = static_cast<int>(std::ceil(radiusMetres * 100.0 / kTerrainCellCm));
    const int radius = std::clamp(cellsToRim + 3, 1, kTerrainHalf - 1);
    auto& r = repair_;
    if (r.radius != radius) {
        r = {};
        r.radius = radius;
        r.dueMs = changedWorld ? nowMs + 1000 : nowMs;
    }
    int64_t holeX = 0, holeY = 0;
    bool repairDue = false;
    if (haveHeights_ && nowMs >= r.dueMs && nowMs >= nextDiscoveryMs_) {
        repairDue = nextHole(playerCellX, playerCellY, holeX, holeY);
        if (!repairDue) finishRepair(nowMs, radiusMetres);
    }

    if (stopped && !moved && !retryCentre && !repairDue) {
        if (nowMs - lastPublishMs_ >= 1000 && pendingPublish_) {
            publish(playerCellX, playerCellY);
            lastPublishMs_ = nowMs;
            pendingPublish_ = false;
        }
        return;
    }
    // Streaming can leave the entire actor list without a usable landscape.
    // Back off only in that case. Never hold up an active sampling pass.
    if (nowMs < nextDiscoveryMs_) return;
    if (!discoverLandscapes(world, playerLocation, changedWorld)) {
        nextDiscoveryMs_ = nowMs + 250;
        if (changedWorld) SN2MM_INFO("terrain: waiting for landscape components");
        return;
    }
    if (changedWorld) {
        SN2MM_INFO("terrain: %d proxy groups, cell %.0f m, grid %dx%d", groupCount_,
                   kTerrainCellCm / 100.0, kTerrainCells, kTerrainCells);
    }
    LARGE_INTEGER sliceStart;
    QueryPerformanceCounter(&sliceStart);
    int spent = 0;
    if (retryCentre) {
        ++spent;
        recovered = std::isfinite(sampleCell(playerCellX, playerCellY));
        if (recovered) {
            SN2MM_INFO("terrain: centre recovered after streaming, resuming fill");
        } else if (!haveHeights_ && (++r.edgeProbe % 2 == 0) && elapsedUs(sliceStart) < 1000.0) {
            // An empty disc may start at a gap in the landscape. Occasionally
            // look away from the centre so a loaded sector can start a pass.
            const int probe = r.edgeProbe / 2 - 1;
            const int distance = std::max(1, cellsToRim / (probe % 8 < 4 ? 2 : 1));
            const int dx[] = {1, 0, -1, 0};
            const int dy[] = {0, 1, 0, -1};
            ++spent;
            recovered = std::isfinite(sampleCell(playerCellX + dx[probe % 4] * distance,
                                                 playerCellY + dy[probe % 4] * distance));
        }
    }
    if (terrainFillRestart(moved || recovered, fillExhausted_, windowHalf_)) {
        fillExhausted_ = false;
        cursorCol_ = 0;
        windowHalf_ = 0;
        ringProbed_ = 0;
        ringMissed_ = 0;
    }

    // Keep time for the ordinary fill while moving. Check the clock after
    // every retry because one miss can query every loaded proxy.
    bool repaired = false;
    if (repairDue) {
        const int limit = std::min(256, (moved || !stopped) ? budget_ / 2 : budget_);
        const int before = r.recovered;
        int misses = 0;
        while (spent < limit && elapsedUs(sliceStart) < 1000.0) {
            ++spent;
            ++r.probes;
            if (std::isfinite(sampleCell(holeX, holeY))) {
                ++r.recovered;
                misses = 0;
            } else {
                ++misses;
            }
            ++r.column;
            if (misses >= 64 || !nextHole(playerCellX, playerCellY, holeX, holeY)) break;
        }
        repaired = r.recovered > before;
        if (r.ring > r.radius) {
            finishRepair(nowMs, radiusMetres);
        } else if (misses > 0 && !repaired) {
            // A run of expensive misses should not trigger proxy discovery on
            // every frame. Continue at the next hole, even if this ring is empty.
            r.dueMs = nowMs + (misses >= 64 ? 100 : 30);
        }
    }

    const int maxRing = kTerrainHalf - 1;
    const int beforeFill = spent;
    while (spent < budget_) {
        if (windowHalf_ > maxRing || fillExhausted_) {
            break;  // grid full, or nothing further out to sample
        }
        const int ring = windowHalf_;
        const int cells = ringCellCount(ring);
        if (cursorCol_ >= cells) {
            // A whole ring that came back empty is the signal to stop. The
            // landscape streams a few hundred metres around the player while the
            // cache window is a kilometre wide, so without this check the outer
            // rings are thousands of queries whose answer is always "no landscape
            // here" - measured at 12968 misses out of 16008 samples.
            if (ring > 0 && ringProbed_ > 0 && ringMissed_ * 10 >= ringProbed_ * 9) {
                fillExhausted_ = true;
                SN2MM_INFO("terrain fill stopped at ring %d: %d of %d cells had no "
                           "landscape on this pass",
                           ring, ringMissed_, ringProbed_);
                break;
            }
            cursorCol_ = 0;
            ++windowHalf_;
            ringProbed_ = 0;
            ringMissed_ = 0;
            continue;
        }
        int di = 0;
        int dj = 0;
        ringCellAt(ring, cursorCol_, &di, &dj);
        ++cursorCol_;

        const int64_t gx = playerCellX + di;
        const int64_t gy = playerCellY + dj;
        const int slot = slotOf(gx, gy);
        const int64_t tag = tagOf(gx, gy);
        // Refresh the nearest cells on movement. The timed pass handles
        // farther misses independently so each step need not rescan the disc.
        const bool nearPlayer = ring <= 2;
        if (tags_[slot] == tag && (!nearPlayer || !std::isnan(cache_[slot]))) {
            // Already sampled: skip it for the cost of a comparison, and do not
            // charge it to the budget. Charging it was what made the restart
            // useless in practice - the first walk after a restart re-reads all
            // 16129 cells, which at a 64-call budget is four seconds of walking
            // before the first new sample is even attempted.
            continue;
        }
        if (spent > 0 && (spent == beforeFill || spent % 8 == 0) &&
            elapsedUs(sliceStart) >= 2000.0) {
            --cursorCol_;  // Resume with the unqueried cell on the next tick.
            break;
        }
        ++spent;
        ++ringProbed_;
        if (std::isnan(sampleCell(gx, gy))) ++ringMissed_;
    }
    const float sliceUs = static_cast<float>(elapsedUs(sliceStart));
    if (sliceUs > worstSliceUs_) {
        worstSliceUs_ = sliceUs;
    }
    // Walk the budget toward the tick cost we actually want. `GetTickCount64`
    // could not resolve a slice this short; QPC can, so the loop can be closed
    // with a real measurement instead of a guess.
    //
    // The floor is 8, not 64, because a *sample* is not one call: for a cell no
    // loaded landscape covers, sampleWorld tries every proxy in turn, so a point
    // outside the streamed region costs proxyCount calls rather than one. Measured
    // at 13 proxies that is ~240 us per sample. The clock guard also handles
    // a sudden switch from cheap hits to expensive misses.
    if (spent > 0) {
        if (sliceUs > 2000.0f && budget_ > 8) {
            budget_ = budget_ / 2;
            if (budget_ < 8) {
                budget_ = 8;
            }
        } else if (sliceUs < 400.0f && budget_ < 4096) {
            budget_ = budget_ * 2;
        }
    }

    // Republish when the player has crossed into a new cell, or on a slow timer
    // so a fill that is still in progress becomes visible without waiting for
    // the player to move.
    const bool stale = nowMs - lastPublishMs_ >= 1000;
    pendingPublish_ = pendingPublish_ || repaired || spent > beforeFill;
    if (moved || (stale && pendingPublish_) || recovered) {
        pendingPublish_ = false;
        publish(playerCellX, playerCellY);
        lastPublishMs_ = nowMs;
    }
}

void TerrainSampler::publish(int64_t playerCellX, int64_t playerCellY) {
    writeIndex_ = 1 - writeIndex_;
    float* out = view_[writeIndex_];
    haveHeights_ = false;
    for (int j = 0; j < kTerrainCells; ++j) {
        const int64_t gy = playerCellY + (j - kTerrainHalf);
        for (int i = 0; i < kTerrainCells; ++i) {
            const int64_t gx = playerCellX + (i - kTerrainHalf);
            const int slot = slotOf(gx, gy);
            const float h = tags_[slot] == tagOf(gx, gy) ? cache_[slot] : std::nanf("");
            out[j * kTerrainCells + i] = h;
            haveHeights_ = haveHeights_ || std::isfinite(h);
        }
    }
    // The view's cell (0, 0) is centred on the player's *cell*, not on the
    // player. Keeping the grid world aligned is what lets the cache be reused:
    // a grid that slid with the player would resample every cell on every step.
    origins_[writeIndex_][0] = (static_cast<double>(playerCellX) + 0.5) * kTerrainCellCm;
    origins_[writeIndex_][1] = (static_cast<double>(playerCellY) + 0.5) * kTerrainCellCm;
    publishedCellX_ = playerCellX;
    publishedCellY_ = playerCellY;
    published_.store(writeIndex_, std::memory_order_release);

    const uint64_t n = sequence_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 3 || n % 60 == 0) {
        // Sample the cell under the player as well as the bookkeeping. The
        // counts alone cannot tell "the terrain layer is drawing" from "the
        // terrain layer is drawing the wrong numbers": both look like a filled
        // disc. The player's own cell is the one value whose correct magnitude is
        // known from the HUD - if the readout says 5 m and this says 300 m, the
        // heights or the surface reference are wrong, not the palette.
        const int slot = slotOf(playerCellX, playerCellY);
        const float here = (tags_[slot] == tagOf(playerCellX, playerCellY)) ? cache_[slot]
                                                                            : std::nanf("");
        float lowest = std::nanf("");
        float highest = std::nanf("");
        for (int j = 0; j < kTerrainCells; ++j) {
            for (int i = 0; i < kTerrainCells; ++i) {
                const int64_t gx = playerCellX + (i - kTerrainHalf);
                const int64_t gy = playerCellY + (j - kTerrainHalf);
                const int s = slotOf(gx, gy);
                if (tags_[s] != tagOf(gx, gy)) {
                    continue;
                }
                const float v = cache_[s];
                if (std::isnan(lowest) || v < lowest) {
                    lowest = v;
                }
                if (std::isnan(highest) || v > highest) {
                    highest = v;
                }
            }
        }
        SN2MM_INFO("terrain grid #%llu: %d ring, %llu samples (%llu without landscape), "
                   "worst slice %.0f us of %d calls; here %.1f m, range %.1f..%.1f m",
                   static_cast<unsigned long long>(n), windowHalf_,
                   static_cast<unsigned long long>(samples_),
                   static_cast<unsigned long long>(misses_), worstSliceUs_, budget_,
                   static_cast<double>(here) / 100.0, static_cast<double>(lowest) / 100.0,
                   static_cast<double>(highest) / 100.0);
    }
    worstSliceUs_ = 0.0;
}

float TerrainSampler::heightAtWorld(double xCm, double yCm) const {
    // Delegates to the snapshot-level helper so there is one copy of the
    // bilinear math: the renderer interpolates the published view directly, and
    // two implementations would drift the moment either one is tuned.
    return terrainHeightAt(snapshot(), xCm, yCm);
}

TerrainSnapshot TerrainSampler::snapshot() const {
    TerrainSnapshot out;
    const int index = published_.load(std::memory_order_acquire);
    if (index < 0) {
        return out;
    }
    out.heights = view_[index];
    out.cellCm = kTerrainCellCm;
    out.originX = origins_[index][0];
    out.originY = origins_[index][1];
    out.sequence = sequence_.load(std::memory_order_relaxed);
    out.valid = true;
    return out;
}

}  // namespace sn2mm
