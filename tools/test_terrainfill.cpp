// test_terrainfill.cpp - guards "does the terrain fill ever start again".
//
// The disc looked like it only loaded a radius around the player: walk north for
// half a kilometre and the south half of the map went back to bare background.
// It was not a radius. The ring walk ends in two ways, and only one of them was
// allowed to restart:
//
//   * a whole ring comes back empty, which sets fillExhausted - moving cleared
//     that, and that path worked;
//   * the walk simply runs out of rings. windowHalf > maxRing is the loop's own
//     guard, so nothing recorded that the fill was finished. A player who stood
//     still long enough for all 128 rings to close kept that window for the rest
//     of the session, and every cell entered afterwards published as NaN.
//
// The bug is one missing comparison in a condition, which is the kind of thing a
// screenshot cannot show and a log only hints at (16129 samples, never growing).
// These assertions pin both ends of it: the finished walk must restart, and a
// walk that is still in progress must not.
#include <cstdio>

#include "game/terrain.h"

using sn2mm::kTerrainHalf;
using sn2mm::terrainFillRestart;

namespace {

int g_failures = 0;

void checkTrue(const char* what, bool ok) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

void testFinishedWalkRestarts() {
    // The regression: every ring closed, no futility verdict, player moved.
    checkTrue("a walk that ran out of rings restarts when the player moves",
              terrainFillRestart(true, false, kTerrainHalf));

    // The loop's guard is windowHalf > maxRing, so anything at or past the last
    // ring boundary counts as finished. Pinning both sides of it keeps the
    // predicate and the loop from drifting apart.
    checkTrue("one ring past the last ring restarts", terrainFillRestart(true, false, kTerrainHalf + 7));
    checkTrue("the last ring boundary itself restarts",
              terrainFillRestart(true, false, kTerrainHalf));
}

void testWalkInProgressKeepsGoing() {
    // Still filling: restarting here would throw away the cursor every step and
    // the walk would never get past its first ring.
    checkTrue("a fresh walk does not restart", !terrainFillRestart(true, false, 0));
    checkTrue("the outermost ring does not restart yet",
              !terrainFillRestart(true, false, kTerrainHalf - 1));
    checkTrue("the ring before that does not restart",
              !terrainFillRestart(true, false, kTerrainHalf - 2));
}

void testFutilityPathStillWorks() {
    // The path that already worked must keep working: the walk gave up because
    // nothing further out was loaded, and moving may bring new landscape into
    // range.
    checkTrue("a futility stop restarts when the player moves",
              terrainFillRestart(true, true, 33));
    checkTrue("a futility stop at ring zero restarts", terrainFillRestart(true, true, 0));
}

void testLateStreaming() {
    sn2mm::TerrainRetry retry;
    checkTrue("do not interrupt a busy walk", !retry.due(5000, false, true));
    checkTrue("empty centre starts a cooldown", !retry.due(6000, true, true));
    for (int t = 6001; t < 7000; ++t) {
        checkTrue("bounded retry rate", !retry.due(t, true, true));
    }
    checkTrue("stationary player retries a missed centre", retry.due(7000, true, true));
    checkTrue("still missing has another cooldown", !retry.due(7400, true, true));
    checkTrue("late streaming can recover", retry.due(8100, true, true));
    checkTrue("valid centre stays cached", !retry.due(10000, true, false));
    checkTrue("new missing area has a fresh cooldown", !retry.due(11000, true, true));
}

void testStandingStillNeverRestarts() {
    // Restarting without moving would re-walk the same window forever: the tag
    // comparison makes it cheap, not free, and it would starve the budget that
    // the outer rings need.
    checkTrue("standing still does not restart a finished walk",
              !terrainFillRestart(false, false, kTerrainHalf));
    checkTrue("standing still does not restart a futility stop",
              !terrainFillRestart(false, true, 33));
}

}  // namespace

int main() {
    testFinishedWalkRestarts();
    testWalkInProgressKeepsGoing();
    testFutilityPathStillWorks();
    testStandingStillNeverRestarts();
    testLateStreaming();
    if (g_failures == 0) {
        std::printf("PASS: terrain fill restarts\n");
        return 0;
    }
    std::printf("%d failure(s)\n", g_failures);
    return 1;
}
