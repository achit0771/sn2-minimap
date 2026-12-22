// test_trail.cpp - guards the trail ring and the age window.
//
// The two properties that are easy to get subtly wrong and impossible to see on
// screen: the distance gate must not swallow the FIRST point (or a stationary
// player sees an empty map), and the age window must be by time, not by count
// (or "five minutes" quietly becomes twenty-five when you swim slowly).
#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>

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
        check("zero window prunes even at the sample time", buf.prune(0, 0));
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
        sn2mm::TrailSnapshot view;
        store.tick(0.0, 0.0, 1000, 300000.0, 300.0);
        store.tick(1000.0, 0.0, 2000, 300000.0, 300.0);
        store.updateSnapshot(view);
        checkInt("two points before the jump", view.count, 2);
        store.tick(500000.0, 0.0, 3000, 300000.0, 300.0);  // 4.99 km in one tick
        check("teleport invalidates the render view", store.updateSnapshot(view));
        checkInt("teleport restarts the trail", view.count, 1);
        checkNear("restarted at the new position", view.points[0].xCm, 500000.0, 1e-9);
    }

    // --- a normal move is not mistaken for a teleport ---------------------
    {
        sn2mm::TrailStore store;
        sn2mm::TrailSnapshot view;
        store.tick(0.0, 0.0, 1000, 300000.0, 300.0);
        store.tick(40000.0, 0.0, 2000, 300000.0, 300.0);  // 400 m, a fast drive
        store.updateSnapshot(view);
        checkInt("400 m keeps the trail", view.count, 2);
    }

    // --- the store prunes by the window it is given ----------------------
    {
        sn2mm::TrailStore store;
        sn2mm::TrailSnapshot view;
        store.tick(0.0, 0.0, 0, 60000.0, 300.0);
        store.tick(1000.0, 0.0, 30000, 60000.0, 300.0);
        store.updateSnapshot(view);
        checkInt("two points inside the window", view.count, 2);
        // 60 s old is the boundary: it stays, because "older than the window"
        // is a strict comparison and a point exactly at the edge is still
        // inside the five minutes the player asked for.
        store.tick(1000.0, 0.0, 90000, 60000.0, 300.0);
        check("pruning without motion updates the view", store.updateSnapshot(view));
        checkInt("the boundary point stays", view.count, 1);
        checkNear("the boundary is the newer point", view.points[0].xCm, 1000.0, 1e-9);
        store.tick(1000.0, 0.0, 90001, 60000.0, 300.0);
        check("expiration updates the view", store.updateSnapshot(view));
        checkInt("the boundary point expired", view.count, 0);
    }

    // Fill a complete render view, then leave the player still for 1,000
    // ticks. It should be served from the cached positions on every frame.
    {
        sn2mm::TrailStore store;
        sn2mm::TrailSnapshot view;
        check("new render view has no points", !store.updateSnapshot(view) && view.count == 0);
        for (int i = 0; i < sn2mm::kMaxTrailPoints; ++i) {
            store.tick(300.0 * i, -300.0 * i, i, 300000.0, 300.0);
        }
        check("full view copies once", store.updateSnapshot(view));
        checkInt("view holds all positions", view.count, sn2mm::kMaxTrailPoints);
        const double last = 300.0 * (sn2mm::kMaxTrailPoints - 1);
        int refreshes = 0;
        for (int i = 0; i < 1000; ++i) {
            store.tick(last, -last, sn2mm::kMaxTrailPoints + i, 300000.0, 300.0);
            if (store.updateSnapshot(view)) ++refreshes;
        }
        checkInt("stationary frames copy zero times", refreshes, 0);

        store.tick(last, -last, 10000, 0.0, 300.0);
        check("disabling retention clears the view immediately", store.updateSnapshot(view) && view.count == 0);
        store.tick(last, -last, 10001, 0.0, 300.0);
        check("disabled retention does not publish new points", !store.updateSnapshot(view));
        store.tick(last, -last, 10002, 300000.0, 300.0);
        check("re-enabling starts with one point", store.updateSnapshot(view) && view.count == 1);
    }

    {
        sn2mm::TrailStore store;
        sn2mm::TrailSnapshot view;
        const int oldWorld = 0;
        const int nextWorld = 1;
        store.setWorld(&oldWorld);
        store.tick(10.0, 0.0, 0, 300000.0, 0.0);
        store.updateSnapshot(view);
        store.setWorld(&oldWorld);
        check("same world keeps its trail", !store.updateSnapshot(view) && view.count == 1);
        store.setWorld(&nextWorld);
        check("world transition clears before pawn sampling", store.updateSnapshot(view) && view.count == 0);
        store.tick(11.0, 0.0, 1, 300000.0, 0.0);
        check("nearby spawn has no segment to the old world", store.updateSnapshot(view) && view.count == 1);
        checkNear("view contains the new spawn", view.points[0].xCm, 11.0, 1e-9);
        store.setWorld(nullptr);
        check("leaving the world clears the trail", store.updateSnapshot(view) && view.count == 0);
    }

    // Concurrent publication and render reads, including ring wrap. Every
    // accepted snapshot must be a contiguous run of complete positions.
    {
        sn2mm::TrailStore store;
        sn2mm::TrailSnapshot view;
        std::atomic<bool> start{false};
        std::atomic<bool> done{false};
        constexpr int total = 20000;
        std::thread writer([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (int i = 0; i < total; ++i) {
                store.tick(i, -i, i, 300000.0, 0.0);
                if (i % 32 == 0) std::this_thread::yield();
            }
            done.store(true, std::memory_order_release);
        });
        auto consistent = [&] {
            if (view.count < 1 || view.count > sn2mm::kMaxTrailPoints) return false;
            const double first = view.points[0].xCm;
            for (int i = 0; i < view.count; ++i) {
                const auto& pos = view.points[i];
                if (pos.xCm != first + i || pos.yCm != -pos.xCm) return false;
            }
            return true;
        };
        start.store(true, std::memory_order_release);
        bool coherent = true;
        while (!done.load(std::memory_order_acquire)) {
            if (store.updateSnapshot(view)) coherent &= consistent();
            else std::this_thread::yield();
        }
        writer.join();
        store.updateSnapshot(view);
        check("concurrent reads only see coherent positions", coherent && consistent());
        checkInt("wrapped view holds the full ring", view.count, sn2mm::kMaxTrailPoints);
        checkNear("wrapped view ends at the final point", view.points[view.count - 1].xCm, total - 1, 1e-9);
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all trail checks passed\n");
    return 0;
}
