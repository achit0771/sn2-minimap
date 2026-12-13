// trail.h - the player's recent track, for the "which way did I come from" line.
//
// The disc answers "where am I" and bearing.h answers "where is the thing I am
// heading for". Neither answers the question a player asks after thirty seconds
// of swimming through a cave: where did I come from. That is what this records.
//
// Two decisions worth stating, because both are the kind that look arbitrary
// until they are wrong:
//
// Sampling is by DISTANCE, not by frame. At 220 fps a per-frame buffer would be
// full in ten seconds, and a player treading water would write a thousand points
// at one spot - the trail would then read as a blob, and the buffer would have no
// room for the part of the route that actually moved.
//
// Points are dropped by AGE, not by count alone. "The last five minutes" is what
// the plan asks for, and a count-only ring silently shrinks that window when the
// player moves fast: at 20 m/s a 2048-point ring at 3 m spacing is five minutes
// of track, but at 3 m/s it would be twenty-five.
#pragma once

#include <atomic>
#include <cstdint>

namespace sn2mm {

// Five minutes at 3 m spacing covers 3 km of route; a 20 m/s vehicle covers
// 6 km in that time, so the ring is sized for the fast case and the oldest
// points fall off the back. Losing the far end of a long drive is the right
// trade: the part near the player is the part being navigated by.
constexpr int kMaxTrailPoints = 2048;

struct TrailPoint {
    double xCm = 0.0;
    double yCm = 0.0;
    uint64_t ms = 0;  // GetTickCount64 at the moment the point was taken
};

// The ring itself: no threads, no config, no drawing. This is the part worth a
// unit test, and the part a test can actually reach.
class TrailBuffer {
public:
    // Appends a point unless the player has not moved `sampleMetres` since the
    // last one. Returns true when a point was appended.
    //
    // The first point is always taken: "no trail yet" and "standing still" have
    // to be distinguishable, or a player who loads a save and does not move sees
    // an empty map with no explanation.
    bool add(double xCm, double yCm, uint64_t nowMs, double sampleMetres);

    // Drops every point older than `windowMs`. Called after add(), so the point
    // that just fell out of the window is the one removed first.
    //
    // A window of zero means "keep nothing", which is also what a disabled trail
    // asks for - and is deliberately not special-cased into "keep everything",
    // because that would make trailMinutes: 0 mean the opposite of what it says.
    void prune(uint64_t nowMs, uint64_t windowMs);

    int count() const { return count_; }

    // 0 is the oldest point. Clamped rather than asserted: the drawing code
    // walks a snapshot that the game thread may have pruned since, and an
    // out-of-range read that returns the nearest point is a frame drawn slightly
    // short, while an assert would be a crash in the game.
    const TrailPoint& at(int i) const;

    void clear();

private:
    TrailPoint points_[kMaxTrailPoints];
    int head_ = 0;  // index of the oldest point
    int count_ = 0;
};

// What the render thread gets to see: a private copy, taken once per frame.
//
// A copy rather than a pointer into the live ring because the game thread
// overwrites the oldest slot the moment the ring wraps, and the render thread is
// half way through that slot at 220 fps.
struct TrailSnapshot {
    TrailPoint points[kMaxTrailPoints];
    int count = 0;
    uint64_t sequence = 0;  // add ordinal, for "did anything change" checks
};

// The thread-safe wrapper. add() from the game thread, snapshot() from the
// render thread.
//
// The hand-off is a seqlock rather than the double buffer the marker scanner
// uses. The marker scan publishes a whole array it has just built into a spare
// slot, so a flip is free; this ring is appended to in place, and a double
// buffer would mean copying all 48 KB on every tick. A seqlock pays one 48 KB
// copy per *frame* instead, on the side that is reading anyway, and the writer
// never blocks.
class TrailStore {
public:
    // Called from the world tick. `windowMs` and `sampleMetres` come from the
    // config, so a config reload changes the trail on the next tick rather than
    // at the next restart.
    void tick(double xCm, double yCm, uint64_t nowMs, double windowMs, double sampleMetres);

    TrailSnapshot snapshot() const;

    // Drops everything. Called when the world changes under us (a load, a
    // teleport), because a line from the old save's last position to this one
    // would be a straight 4 km stroke across the map that never happened.
    void reset();

    // A jump this large between two consecutive ticks is a load or a teleport,
    // not swimming. 500 m in one tick is far beyond any vehicle in the game.
    static constexpr double kTeleportMetres = 500.0;

private:
    TrailBuffer buffer_;
    // Odd while the game thread is mutating. The reader copies, then re-reads:
    // an unchanged even value proves nothing moved underneath the copy.
    mutable std::atomic<uint64_t> seq_{0};
    uint64_t adds_ = 0;  // add ordinal, published with the copy
    double lastXCm_ = 0.0;
    double lastYCm_ = 0.0;
    bool haveLast_ = false;
};

}  // namespace sn2mm
