// test_trail.cpp - guards the trail ring and the age window.
//
// The two properties that are easy to get subtly wrong and impossible to see on
// screen: the distance gate must not swallow the FIRST point (or a stationary
// player sees an empty map), and the age window must be by time, not by count
// (or "five minutes" quietly becomes twenty-five when you swim slowly).
#include <cmath>
#include <cstdio>

#include "ui/trail.h"

namespace {

int g_failures = 0;

void check(const char* what, bool ok) {
    if (ok) {
        return;
    }
    std::printf("FAIL %s\n", what);
    ++g_failures;
}

void checkInt(const char* what, int got, int want) {
    if (got == want) {
        return;
    }
    std::printf("FAIL %-44s got %4d  want %4d\n", what, got, want);
    ++g_failures;
}

void checkNear(const char* what, double got, double want, double tol) {
    if (std::fabs(got - want) <= tol) {
        return;
    }
    std::printf("FAIL %-44s got %9.4f  want %9.4f\n", what, got, want);
    ++g_failures;
}

}  // namespace

int main() {
    // --- the first point is always taken ---------------------------------
    // A player who loads a save and does not move must still see a trail
    // start, otherwise "no trail" and "standing still" are the same picture.
    {
        sn2mm::TrailBuffer buf;
        check("first point taken", buf.add(0.0, 0.0, 1000, 300.0));
        checkInt("first point counted", buf.count(), 1);
    }

    // --- distance sampling ------------------------------------------------
    // 3 m gate: 2.9 m is not a new point, 3.0 m is.
    {
        sn2mm::TrailBuffer buf;
        buf.add(0.0, 0.0, 1000, 300.0);
        check("2.9 m is not a sample", !buf.add(290.0, 0.0, 1100, 300.0));
        checkInt("still one point", buf.count(), 1);
        check("3.0 m is a sample", buf.add(300.0, 0.0, 1200, 300.0));
        checkInt("now two points", buf.count(), 2);
        // Diagonals count too: 3 m on each axis is 4.24 m, well past the gate.
        check("diagonal is a sample", buf.add(600.0, 300.0, 1300, 300.0));
        checkInt("now three points", buf.count(), 3);
    }

    // --- the ring overwrites the oldest, not the newest -------------------
    {
        sn2mm::TrailBuffer buf;
        // Fill past capacity with 1 cm steps, so every add is taken.
        const int total = sn2mm::kMaxTrailPoints + 10;
        for (int i = 0; i < total; ++i) {
            buf.add(static_cast<double>(i) * 1.0, 0.0, 1000 + i, 0.0);
        }
        checkInt("ring is full, not over", buf.count(), sn2mm::kMaxTrailPoints);
        // The oldest surviving point is the 10th one, not the 0th: the first ten
        // were overwritten by the last ten.
        checkNear("oldest surviving x", buf.at(0).xCm, 10.0, 1e-9);
        checkNear("newest x", buf.at(buf.count() - 1).xCm, static_cast<double>(total - 1), 1e-9);
    }

    // --- the age window is by time ---------------------------------------
    // Five minutes: a point 299 s old stays, 301 s old goes.
    {
        sn2mm::TrailBuffer buf;
        const uint64_t window = 5ull * 60ull * 1000ull;
        buf.add(0.0, 0.0, 0, 0.0);
        buf.add(1000.0, 0.0, 299000, 0.0);
        buf.prune(299000, window);
        checkInt("299 s old survives", buf.count(), 2);
        buf.prune(301000, window);
        checkInt("301 s old is dropped", buf.count(), 1);
        checkNear("the surviving point is the newer one", buf.at(0).xCm, 1000.0, 1e-9);
    }

    // --- a zero window keeps nothing -------------------------------------
    // trailMinutes: 0 must mean "off", not "forever".
    {
        sn2mm::TrailBuffer buf;
        buf.add(0.0, 0.0, 0, 0.0);
        buf.prune(1, 0);
        checkInt("zero window drops everything", buf.count(), 0);
    }

    // --- a clock that goes backwards does not wipe the trail -------------
    {
        sn2mm::TrailBuffer buf;
        buf.add(0.0, 0.0, 500000, 0.0);
        buf.prune(1000, 60000);
        checkInt("backwards clock keeps the trail", buf.count(), 1);
    }

    // --- at() clamps instead of reading out of bounds --------------------
    {
        sn2mm::TrailBuffer buf;
        buf.add(7.0, 8.0, 0, 0.0);
        checkNear("at(-1) is the oldest", buf.at(-1).xCm, 7.0, 1e-9);
        checkNear("at(999) is the newest", buf.at(999).xCm, 7.0, 1e-9);
    }

    // --- the store resets on a teleport ----------------------------------
    // A load puts the player 4 km away; a line across that is a stroke that
    // never happened.
    {
        sn2mm::TrailStore store;
        store.tick(0.0, 0.0, 1000, 300000.0, 300.0);
        store.tick(1000.0, 0.0, 2000, 300000.0, 300.0);
        checkInt("two points before the jump", store.snapshot().count, 2);
        store.tick(500000.0, 0.0, 3000, 300000.0, 300.0);  // 4.99 km in one tick
        const sn2mm::TrailSnapshot after = store.snapshot();
        checkInt("teleport restarts the trail", after.count, 1);
        checkNear("restarted at the new position", after.points[0].xCm, 500000.0, 1e-9);
    }

    // --- a normal move is not mistaken for a teleport ---------------------
    {
        sn2mm::TrailStore store;
        store.tick(0.0, 0.0, 1000, 300000.0, 300.0);
        store.tick(40000.0, 0.0, 2000, 300000.0, 300.0);  // 400 m, a fast drive
        checkInt("400 m keeps the trail", store.snapshot().count, 2);
    }

    // --- the store prunes by the window it is given ----------------------
    {
        sn2mm::TrailStore store;
        store.tick(0.0, 0.0, 0, 60000.0, 0.0);
        store.tick(1000.0, 0.0, 30000, 60000.0, 0.0);
        checkInt("two points inside the window", store.snapshot().count, 2);
        // 60 s old is the boundary: it stays, because "older than the window"
        // is a strict comparison and a point exactly at the edge is still
        // inside the five minutes the player asked for.
        store.tick(2000.0, 0.0, 90000, 60000.0, 0.0);
        checkInt("the boundary point stays", store.snapshot().count, 2);
        store.tick(3000.0, 0.0, 95000, 60000.0, 0.0);
        checkInt("the old ones fell out", store.snapshot().count, 2);
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all trail checks passed\n");
    return 0;
}
