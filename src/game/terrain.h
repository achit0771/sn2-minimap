// terrain.h - the sea floor under the disc.
//
// Where the heights come from
// ---------------------------
// ALandscapeProxy::GetHeightAtLocation is a const query that resolves the world
// height at an XY against the landscape's heightfield. It is O(1) in the number
// of landscape components and needs no texture decode, no mip walk and no PDB
// member offsets - which is why this replaced the "read HeightmapTexture" plan
// in PLAN.md section 4.3.
//
// Three facts were established out of process (tools/probe_height_call.py) and
// are load-bearing here:
//
//   * The ABI is
//         void f(this, TOptional<float>* out, const FVector* loc, int source)
//     - RCX=this, RDX=out, R8=location, R9d=source - which is the hidden-out
//     form of a member returning TOptional<float> by value. TOptional<float> is
//     8 bytes: float value at +0, uint8 isSet at +4.
//
//   * `source` must be 2 (EHeightfieldSource::Complex). Source 1 (Simple)
//     returns "not set" at every sample point in this build, because the simple
//     collision heightfield is not built for a Test-configuration landscape.
//
//   * Within one family the answer does not depend on which proxy is asked: the
//     proxies resolve through a shared ULandscapeInfo, so any proxy with at least
//     one component is a valid entry point. Across families it very much does -
//     see "Several families, one surface" below.
//
// The returned number is already a world Z
// ----------------------------------------
// An earlier version of this file assumed the answer lived in the landscape's
// own frame and added the root ALandscape actor's Z back in. That was wrong:
// measured against 408 actors that physically rest on the floor
// (tools/probe_seabed_anchor.py) the raw answer matches their world Z with a
// median residual of 0.0 m, and this world ships no actor named exactly
// "Landscape" to take a frame from anyway. No offset is applied anywhere now.
//
// Several families, one surface
// -----------------------------
// The world streams LandscapeStreamingProxy actors in groups that differ by how
// many components each has loaded. They are NOT interchangeable: the
// one-component family here stops answering about 260 m from the player, while
// the four-component family keeps answering past 800 m - so picking one family
// at discovery time leaves the outer disc blank (tools/probe_radius_spoke.py).
// A sample therefore asks every family and keeps the highest surface it gets,
// which is the one a top-down map should show.
//
// Cost and threading
// ------------------
// A call is a bilinear fetch out of the heightfield, but it still walks the
// component data, and this build's landscapes are streamed. Everything here
// therefore runs on the game thread, inside the same Tick detour that already
// scans markers, and the render thread only ever reads a published snapshot.
//
// Sampling is incremental on purpose. A full 8 m grid covering the disc's widest
// zoom is about 15 thousand calls; doing that in one tick would be a visible
// hitch, so each tick spends a bounded slice of time and carries on from where
// it left off. The cache is keyed by world cell, so walking around only ever
// fills in the cells that are new.
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

#include "game/types.h"

namespace sn2mm {

// Side length of the published view, in cells. Power of two so the cache slot of
// a world cell is a mask rather than a modulo.
constexpr int kTerrainCells = 128;
constexpr int kTerrainHalf = kTerrainCells / 2;

// One cell is 8 m. At the widest zoom (400 m) the disc's 160 px radius puts a
// cell on 3.2 px, which is already finer than the blocks the renderer draws;
// going finer would cost calls without changing a pixel.
constexpr float kTerrainCellCm = 800.0f;

struct TerrainSnapshot {
    // kTerrainCells x kTerrainCells, row-major, cell (i, j) at index
    // (j + kTerrainHalf) * kTerrainCells + (i + kTerrainHalf). Value is world Z
    // in centimetres; NaN means "not sampled" (outside every loaded landscape
    // component, or not reached yet).
    const float* heights = nullptr;
    float cellCm = kTerrainCellCm;
    // World XY, in centimetres, of the *centre* of cell (0, 0).
    double originX = 0.0;
    double originY = 0.0;
    uint64_t sequence = 0;
    bool valid = false;
};

// World Z at a world XY, in centimetres, read out of a published view - or NaN
// when the surrounding cells have not been sampled.
//
// Free function on the snapshot rather than a method on the sampler so the
// renderer (and the unit test) can interpolate without touching the landscape,
// and so there is exactly one copy of the bilinear math: a second copy living
// in the drawing code is how the two ends drift apart.
inline float terrainHeightAt(const TerrainSnapshot& view, double xCm, double yCm) {
    if (!view.valid || view.heights == nullptr || !(view.cellCm > 0.0f)) {
        return std::nanf("");
    }
    const double fx = (xCm - view.originX) / view.cellCm + kTerrainHalf;
    const double fy = (yCm - view.originY) / view.cellCm + kTerrainHalf;
    if (!(fx >= 0.0) || !(fy >= 0.0) || fx > kTerrainCells - 1 || fy > kTerrainCells - 1) {
        return std::nanf("");
    }
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const int x1 = x0 + 1 < kTerrainCells ? x0 + 1 : x0;
    const int y1 = y0 + 1 < kTerrainCells ? y0 + 1 : y0;
    const float tx = static_cast<float>(fx - x0);
    const float ty = static_cast<float>(fy - y0);

    const float* g = view.heights;
    const float h00 = g[y0 * kTerrainCells + x0];
    const float h10 = g[y0 * kTerrainCells + x1];
    const float h01 = g[y1 * kTerrainCells + x0];
    const float h11 = g[y1 * kTerrainCells + x1];

    // An unsampled cell is skipped rather than treated as zero: zero is a legal
    // height (the sea surface's own plane) and would paint a shelf where there
    // is only an unfilled hole.
    float sum = 0.0f;
    float weight = 0.0f;
    if (!std::isnan(h00)) { sum += h00 * (1 - tx) * (1 - ty); weight += (1 - tx) * (1 - ty); }
    if (!std::isnan(h10)) { sum += h10 * tx * (1 - ty); weight += tx * (1 - ty); }
    if (!std::isnan(h01)) { sum += h01 * (1 - tx) * ty; weight += (1 - tx) * ty; }
    if (!std::isnan(h11)) { sum += h11 * tx * ty; weight += tx * ty; }
    if (weight <= 1.0e-6f) {
        return std::nanf("");
    }
    return sum / weight;
}

// Whether the ring walk has to start over, now that the player has moved.
//
// The walk can end two ways, and only one of them used to be noticed:
//   * it stops early because a whole ring came back empty - that sets
//     fillExhausted, and moving was already allowed to clear it;
//   * it simply runs out of rings. That sets no flag at all: windowHalf > maxRing
//     is the loop's own guard, so nothing recorded that the fill was over.
//
// A player who stands still long enough to fill all 128 rings therefore kept that
// window forever. The fill never ran again, every cell entered afterwards kept
// the NaN that "not sampled" publishes as, and the disc drew background where the
// seabed should be - but only in the direction the player had walked away from,
// which is why it looked like a loading radius rather than a bug.
//
// Pulled out of tick() so the rule is testable: it is two comparisons, and one of
// them is the one that was missing.
inline bool terrainFillRestart(bool moved, bool fillExhausted, int windowHalf) {
    if (!moved) {
        return false;
    }
    return fillExhausted || windowHalf > kTerrainHalf - 1;
}

// Terrain may stream in after the player. A failed query is not a height.
// Revisit the centre when the walk stalls, even if the player stays put.
// When it succeeds, restart the normal ring walk to fill the surrounding area.
class TerrainRetry {
public:
    bool due(uint64_t nowMs, bool stopped, bool missingCentre) {
        if (!missingCentre) {
            nextMs_ = 0;
            return false;
        }
        if (!stopped) return false;
        if (nextMs_ == 0 || nowMs >= nextMs_) {
            const bool retry = nextMs_ != 0;
            nextMs_ = nowMs + 1000;
            return retry;
        }
        return false;
    }
private:
    uint64_t nextMs_ = 0;
};

// A landscape actor plus the identity it had when it was verified.
//
// The two vtable words are what make a cached pointer safe to call into. A
// streamed proxy that was freed and had its address reused by another object is
// still readable, still has a plausible component array, and still points at
// something for the query to call through - which is exactly how the first
// version took the game down (ILandscapeSplineInterface::GetLandscapeInfo, pure
// virtual, called from ALandscapeProxy::GetHeightAtLocation). Comparing the
// vtable words turns "reads like a proxy" into "is this proxy".
struct ProxyActor {
    void* ptr = nullptr;
    // ALandscapeProxy's own vtable (first word of the UObject).
    void* vtable = nullptr;
    // Vtable of the ILandscapeSplineInterface subobject at +0x2E8. The height
    // query calls through it at +0x18 without a null test.
    void* splineVtable = nullptr;
    // Tick this entry was last verified in. Verification is a VirtualQuery system
    // call and a fill issues thousands of samples per tick, so the answer is
    // reused within a tick. It cannot be reused across one: the game thread does
    // not free actors while our own code is running, but it does between ticks.
    uint64_t checkedTick = 0;
};

// Memo of "is this UClass a landscape proxy", keyed by the class pointer.
//
// A UClass pointer is stable for the life of the process, so the answer never has
// to be recomputed - and that matters because discovery now runs once per tick
// over every actor in the level (~19k of them) to guarantee the proxy list comes
// from live objects. Without the memo that is an FName resolution per actor per
// tick; with it, a pointer compare for all but the few hundred distinct classes.
//
// Linear search on purpose: the class set is tiny and this is called from the game
// thread only, where a 512-entry scan is far cheaper than the FName lookup it
// replaces.
struct ProxyClassCache {
    static constexpr int kSlots = 512;
    const void* classes[kSlots] = {};
    bool verdict[kSlots] = {};
    int used = 0;

    bool lookup(const void* cls, bool* out) const {
        for (int i = 0; i < used; ++i) {
            if (classes[i] == cls) {
                *out = verdict[i];
                return true;
            }
        }
        return false;
    }
    void store(const void* cls, bool isProxy) {
        if (used >= kSlots) {
            return;  // full: extra classes just fall back to a name lookup
        }
        classes[used] = cls;
        verdict[used] = isProxy;
        ++used;
    }
};

class TerrainSampler {
public:
    bool init(uintptr_t moduleBase);

    // Samples more of the grid. Game thread only: it reads the live landscape.
    //
    // The radius selects which cached misses to revisit after streaming.
    void tick(void* world, const FVector& playerLocation, uint64_t nowMs, int radiusMetres = 150);

    // The most recent published view. Safe from the render thread.
    TerrainSnapshot snapshot() const;

    // World Z at a world XY, in centimetres, from the published view - or NaN
    // when the cell has not been sampled. Render thread only; it never touches
    // the landscape.
    float heightAtWorld(double xCm, double yCm) const;

private:
    // `verbose` logs each family and what it answers at the player. Discovery
    // now runs once per sampling tick, so that has to be off by default - the
    // walk is the safety mechanism, and a log line per tick would bury the log.
    bool discoverLandscapes(void* world, const FVector& playerLocation, bool verbose);
#ifdef SN2MM_TEST_TERRAIN
    friend struct TerrainTest;
#endif
    // Height at a world XY, in centimetres, or NaN when no landscape covers it.
    float sampleWorld(double xCm, double yCm);
    void publish(int64_t playerCellX, int64_t playerCellY);
    float sampleCell(int64_t gx, int64_t gy);
    bool nextHole(int64_t cx, int64_t cy, int64_t& gx, int64_t& gy);

    uintptr_t base_ = 0;
    bool ready_ = false;

    // FName resolution, same pair the marker scanner uses. Duplicated rather
    // than shared because the two are independent features: a future game patch
    // that breaks the marker layer's classification should not take the terrain
    // down with it, and neither should be able to break the other at startup.
    using FnGetEntry = const void* (*)(uint32_t nameId);
    using FnEntryGetName = void (*)(const void* self, wchar_t* out);
    using FnGetHeightAtLocation = void (*)(const void* self, void* out, const FVector* location,
                                           int source);

    FnGetEntry getEntry_ = nullptr;
    FnEntryGetName entryGetName_ = nullptr;
    FnGetHeightAtLocation getHeight_ = nullptr;

    // One family of landscape proxies: actors that share a component count and
    // answer for the same surface. A streamed world carries several families and
    // they cover different areas - here the one-component family only answers
    // within ~260 m of the player while the four-component family answers out to
    // at least 800 m - so a sample has to ask every family and take the highest
    // surface, not pick one family at discovery time.
    // Sixteen is well over the two this world ships, and each group only needs
    // one reachable member to answer: the proxies within a family all resolve
    // through the same ULandscapeInfo, so the rest are a fallback chain.
    static constexpr int kMaxGroups = 16;
    // Per family, not for fallback breadth: this world ships 13 one-component
    // proxies and only some of them cover the outer ring. Capping the list at the
    // first few left the wide zoom asking the deep family for terrain that a
    // shallow proxy already had.
    static constexpr int kMaxProxiesPerGroup = 32;
    struct ProxyGroup {
        ProxyActor actors[kMaxProxiesPerGroup] = {};
        int count = 0;
        int32_t comps = 0;
    };
    ProxyGroup groups_[kMaxGroups] = {};
    int groupCount_ = 0;
    // Which group answered last, so the common case is one call.
    int lastGoodGroup_ = 0;
    // Bumped once per tick. Proxy verification (a VirtualQuery per pointer) is
    // cached against it, so a fill costs one check per proxy per tick rather than
    // one per sample - which at 13 proxies and thousands of samples per tick was
    // the difference between a 28 ms stall and none.
    uint64_t verifyEpoch_ = 0;
    // "Is this UClass a landscape proxy", memoised by class pointer. The class
    // set is fixed, so this is warm after the first tick and discovery can then
    // run every tick for the price of a pointer compare per actor.
    ProxyClassCache classCache_;

    // World-cell cache. `tags_` holds the packed (gx, gy) each slot was filled
    // from, so a slot that has been reused by a different cell is detectable
    // without zeroing anything - and a height of exactly 0 is a legal height,
    // so a sentinel value would not do.
    float cache_[kTerrainCells * kTerrainCells] = {};
    int64_t tags_[kTerrainCells * kTerrainCells] = {};

    // Published view, double buffered. The game thread fills the slot that is
    // not published, then flips `published_` with one release store.
    float view_[2][kTerrainCells * kTerrainCells] = {};
    double origins_[2][2] = {};  // [buffer][0=X, 1=Y]
    std::atomic<int> published_{-1};
    int writeIndex_ = 0;

    // Where the incremental fill left off: `windowHalf_` is the ring being
    // filled, `cursorCol_` the position within it.
    int cursorCol_ = 0;
    int windowHalf_ = 0;

    // Adaptive query budget shared by the regular walk and visible repairs.
    // A clock guard also limits how long we keep issuing queries in a slice.
    //
    // It starts small on purpose. The first tick after a level load also pays for
    // discovery, and every later call in that tick costs more than the steady
    // state because the proxy list is cold - a budget of 512 measured 62 ms of
    // stall on the first two ticks before the adaptive walk cut it back. Starting
    // at 64 and letting the walk double it keeps the first frames cheap; the
    // whole grid is filled in well under a second either way.
    int budget_ = 64;
    // Longest single tick's fill, in microseconds, since the last publish. Shows
    // up in the grid log so a build that makes the query expensive is visible
    // without a profiler.
    double worstSliceUs_ = 0.0;

    // Per-ring bookkeeping for the futility check: when a ring around the player
    // comes back almost entirely empty, the landscape has stopped streaming and
    // every further ring would be pure waste - a 400 m disc at the wide zoom sits
    // inside a 1 km grid, and the outer half of that grid has no data to find.
    // Counted per ring because a ring is filled across several ticks.
    int ringProbed_ = 0;
    int ringMissed_ = 0;
    // True once the fill has decided there is nothing further out to sample, so
    // the log can say why the grid stopped growing instead of looking stuck.
    bool fillExhausted_ = false;
    TerrainRetry retry_;

    // A second cursor visits only missing cells in the visible disc. It moves
    // with the player without losing progress at each 8 m cell boundary.
    struct Repair {
        int radius = 0;
        int ring = 1;  // The centre has its own retry timer.
        int column = 0;
        int edgeProbe = 0;
        int probes = 0;
        int recovered = 0;
        uint64_t dueMs = 0;
    } repair_;
    bool haveHeights_ = false;
    void finishRepair(uint64_t nowMs, int radiusMetres);

    void* lastWorld_ = nullptr;
    uint64_t lastPublishMs_ = 0;
    bool pendingPublish_ = false;
    uint64_t nextDiscoveryMs_ = 0;
    int64_t publishedCellX_ = 0;
    int64_t publishedCellY_ = 0;
    std::atomic<uint64_t> sequence_{0};
    uint64_t samples_ = 0;
    uint64_t misses_ = 0;
};

}  // namespace sn2mm
