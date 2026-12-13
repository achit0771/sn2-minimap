// test_geom.cpp - guards the disc-space transform.
//
// Written after worldToDisc() shipped with its two screen axes transposed. That
// bug was invisible in a screenshot because the test heading happened to be the
// one heading where the transposed result is within 3 degrees of correct. So
// this test does not check "looks right at one heading": it pins the compass
// convention at several headings, and pins the two properties that make the
// transpose bug detectable at all - forward maps to screen -Y and starboard to
// screen +X.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "ui/bearing.h"
#include "ui/config.h"
#include "ui/geom.h"
#include "ui/mapprojection.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

int g_failures = 0;

void checkNear(const char* what, double got, double want, double tol) {
    if (std::fabs(got - want) <= tol) {
        return;
    }
    std::printf("FAIL %-46s got %9.4f  want %9.4f\n", what, got, want);
    ++g_failures;
}

// Angle of a disc-space vector in degrees clockwise from straight up. This is
// what a player reads off the minimap: 0 = marker at the top, 90 = at the right.
double bearingOf(float x, float y) {
    const double deg = std::atan2(static_cast<double>(x), -static_cast<double>(y)) * 180.0 / kPi;
    return std::fmod(deg + 360.0, 360.0);
}

// Compass heading (degrees, 0 = north) -> internal heading in radians.
double headingForCompass(double compassDeg) {
    return (compassDeg - 90.0) * kPi / 180.0;
}

void checkPoint(const char* what, double bearing, const char* want) {
    const char* got = sn2mm::compassPoint(bearing);
    if (std::strcmp(got, want) == 0) {
        return;
    }
    std::printf("FAIL %-46s got %-4s want %-4s (bearing %.2f)\n", what, got, want, bearing);
    ++g_failures;
}

void expectNorthAt(const char* what, double compassDeg, double wantBearingDeg) {
    const float kScale = 100.0f;
    float x = 0.0f;
    float y = 0.0f;
    // North is world -Y (measured, see NOTES.md).
    sn2mm::worldToDisc(0.0, -1.0, headingForCompass(compassDeg), kScale, &x, &y);
    checkNear(what, bearingOf(x, y), wantBearingDeg, 0.5);
}

}  // namespace

int main() {
    // --- the compass convention -------------------------------------------
    // Facing north, north is dead ahead: marker at 12 o'clock.
    expectNorthAt("facing N, N marker", 0.0, 0.0);
    // Facing east, north is over the left shoulder: marker at 9 o'clock.
    expectNorthAt("facing E, N marker", 90.0, 270.0);
    // Facing south, north is behind: marker at 6 o'clock.
    expectNorthAt("facing S, N marker", 180.0, 180.0);
    // Facing west, north is over the right shoulder: marker at 3 o'clock.
    expectNorthAt("facing W, N marker", 270.0, 90.0);

    // The heading where the old transposed code was within 3 degrees of
    // correct. Pinned explicitly so the regression cannot come back through
    // a "close enough" tolerance.
    expectNorthAt("facing 39 deg, N marker", 39.0, 321.0);

    // --- axis roles --------------------------------------------------------
    // A point straight ahead must land straight up (-Y), never sideways.
    {
        float x = 0.0f;
        float y = 0.0f;
        const double h = headingForCompass(0.0);  // facing north
        sn2mm::worldToDisc(0.0, -1.0, h, 100.0, &x, &y);  // north is ahead
        checkNear("ahead -> screen X is zero", x, 0.0, 1e-3);
        checkNear("ahead -> screen Y is negative", y, -100.0, 1e-3);
    }
    // A point to starboard must land to the right (+X), never upwards.
    {
        float x = 0.0f;
        float y = 0.0f;
        const double h = headingForCompass(0.0);  // facing north
        sn2mm::worldToDisc(1.0, 0.0, h, 100.0, &x, &y);  // east is starboard
        checkNear("starboard -> screen X is positive", x, 100.0, 1e-3);
        checkNear("starboard -> screen Y is zero", y, 0.0, 1e-3);
    }

    // --- scale and radius --------------------------------------------------
    // An offset at `scale` distance from the player lands on the rim.
    {
        float x = 0.0f;
        float y = 0.0f;
        sn2mm::worldToDisc(0.0, -50.0, headingForCompass(0.0), 2.0, &x, &y);
        const double len = std::sqrt(static_cast<double>(x) * x + static_cast<double>(y) * y);
        checkNear("rim distance honours scale", len, 100.0, 1e-3);
    }

    // --- the compass readout ----------------------------------------------
    // headingForCompass() is the inverse of compassDegrees(); chaining them must
    // be the identity for every compass direction, not just the four cardinals.
    // A quarter-turn slip here would print a bearing that is 90 degrees off
    // while the disc still looked right, which is the same failure shape as the
    // transpose bug.
    for (int deg = 0; deg < 360; deg += 1) {
        const double got = sn2mm::compassDegrees(headingForCompass(deg));
        checkNear("bearing round-trips", got, deg, 1e-6);
    }
    checkNear("heading 0 is east", sn2mm::compassDegrees(0.0), 90.0, 1e-9);
    checkNear("heading -pi/2 is north", sn2mm::compassDegrees(-kPi / 2.0), 0.0, 1e-9);
    checkNear("bearing wraps below zero", sn2mm::compassDegrees(-kPi), 270.0, 1e-9);
    checkNear("bearing wraps above 360", sn2mm::compassDegrees(3.0 * kPi / 2.0), 0.0, 1e-9);

    // 16-point names: each sector centred on its own label, and 360 must wrap to
    // N rather than falling off the end of the table.
    checkPoint("point N", 0.0, "N");
    checkPoint("point NE", 45.0, "NE");
    checkPoint("point E", 90.0, "E");
    checkPoint("point SSW", 202.5, "SSW");
    checkPoint("point NW", 315.0, "NW");
    checkPoint("point 360 wraps to N", 360.0, "N");
    checkPoint("point -90 wraps to W", -90.0, "W");
    checkPoint("point 39 deg", 39.0, "NE");

    // The readout prints an integer bearing. 359.7 must come out as 0 (which the
    // format widens to "000"), not as 360 - the wrap has to happen after
    // rounding, or north reads as a 360th degree no compass has.
    checkNear("bearing int rounds 0.4 down",
              sn2mm::compassBearingInt(headingForCompass(0.4)), 0.0, 0.0);
    checkNear("bearing int rounds 0.6 up", sn2mm::compassBearingInt(headingForCompass(0.6)), 1.0,
              0.0);
    checkNear("bearing int of due east", sn2mm::compassBearingInt(headingForCompass(90.0)), 90.0,
              0.0);
    checkNear("bearing int wraps 359.6 to 0",
              sn2mm::compassBearingInt(headingForCompass(359.6)), 0.0, 0.0);
    checkNear("bearing int keeps 359.4 as 359",
              sn2mm::compassBearingInt(headingForCompass(359.4)), 359.0, 0.0);

    // A real frame from the shipped build, so the convention is pinned against
    // the game rather than against this file's own idea of north. The log line
    // was `fwd=(0.87 -0.48 0.00) heading=-29.0 deg`, and the player was standing
    // at the lifepod looking north-east: +X is east, -Y is north, so the bearing
    // has to land in the low 60s, not the 20s or the 150s. A sign or quarter-turn
    // error in compassDegrees() would show up here as a number in the wrong
    // quadrant while the north marker on the disc still looked right.
    {
        const double h = std::atan2(-0.48, 0.87);
        checkNear("logged frame: fwd (0.87 -0.48) is ENE", sn2mm::compassDegrees(h), 61.1, 0.2);
        checkPoint("logged frame: fwd (0.87 -0.48)", sn2mm::compassDegrees(h), "ENE");
    }

    // --- marker placement --------------------------------------------------
    // The disc is 100 px in radius and covers 100 m to the rim, so one metre is
    // one pixel. That choice is deliberate: it makes every expected value below
    // readable without arithmetic, and a scale error shows up as a wrong number
    // rather than as a plausible-looking one.
    {
        const double h = headingForCompass(0.0);  // facing north
        // A beacon 50 m dead ahead sits halfway up the disc.
        sn2mm::MarkerPlacement p = sn2mm::placeMarker(0.0, -50.0, h, 100.0, 100.0, true);
        checkNear("marker ahead: 50 m -> 50 px up", p.y, -50.0, 1e-3);
        checkNear("marker ahead: no sideways drift", p.x, 0.0, 1e-3);
        if (p.onRim) {
            std::printf("FAIL %-46s clamped at 50 of 100 m\n", "marker ahead stays inside");
            ++g_failures;
        }

        // A beacon on the rim is drawn, not clamped away.
        p = sn2mm::placeMarker(0.0, -99.0, h, 100.0, 100.0, true);
        if (p.onRim) {
            std::printf("FAIL %-46s reported clamped at 99 of 100 m\n", "marker rim is inside");
            ++g_failures;
        }

        // 400 m ahead is off the disc: it clamps to the rim and keeps its
        // direction, which is the whole reason the clamp exists.
        p = sn2mm::placeMarker(0.0, -400.0, h, 100.0, 100.0, true);
        if (!p.onRim) {
            std::printf("FAIL %-46s 400 m did not clamp\n", "far marker clamps");
            ++g_failures;
        }
        checkNear("clamped marker: still straight up", p.x, 0.0, 1e-3);
        checkNear("clamped marker: at the rim", p.y, -98.5, 0.5);

        // Same marker with the clamp turned off is dropped rather than drawn at
        // a position it does not have.
        p = sn2mm::placeMarker(0.0, -400.0, h, 100.0, 100.0, false);
        if (sn2mm::markerVisible(p, false)) {
            std::printf("FAIL %-46s drawn despite clamp disabled\n", "unclamped far marker hidden");
            ++g_failures;
        }

        // Scale is the thing most likely to be silently wrong: a marker at half
        // the disc's range must land at half its radius, whatever the numbers.
        p = sn2mm::placeMarker(0.0, -25.0, h, 220.0, 50.0, true);
        checkNear("half range -> half radius", p.y, -110.0, 1e-3);
    }

    // A marker to starboard must land right of centre, not above it - the same
    // transposed-axis failure the disc transform had, checked again at the
    // marker layer because it has its own copy of the scale factor.
    {
        const double h = headingForCompass(0.0);  // facing north
        const sn2mm::MarkerPlacement p = sn2mm::placeMarker(50.0, 0.0, h, 100.0, 100.0, true);
        checkNear("marker to starboard -> +X", p.x, 50.0, 1e-3);
        checkNear("marker to starboard -> no Y", p.y, 0.0, 1e-3);
    }

    // A marker behind the player while facing north must land below centre. This
    // is the one case a sign error in `ahead` cannot hide.
    {
        const double h = headingForCompass(0.0);
        const sn2mm::MarkerPlacement p = sn2mm::placeMarker(0.0, 30.0, h, 100.0, 100.0, true);
        checkNear("marker behind -> below centre", p.y, 30.0, 1e-3);
    }

    // The zoom cycle. N steps forward and must wrap from the widest stop back to
    // the tightest; the reverse direction must wrap the other way rather than
    // producing a negative index, which is the classic way this bug ships (it
    // reads as "the disc suddenly draws nothing" because rangeMetres() indexes
    // out of bounds).
    {
        // Four stops: 0 -> 1 -> 2 -> 3 -> 0 forward.
        int stop = 0;
        for (int i = 0; i < sn2mm::kZoomStopCount; ++i) {
            stop = sn2mm::cycleZoomStop(stop, 1);
        }
        if (stop != 0) {
            std::printf("FAIL %-46s got %d  want 0\n", "zoom cycles back to the first stop", stop);
            ++g_failures;
        }
        // And backwards from the first stop lands on the last, not on -1.
        const int back = sn2mm::cycleZoomStop(0, -1);
        if (back != sn2mm::kZoomStopCount - 1) {
            std::printf("FAIL %-46s got %d  want %d\n", "zoom wraps backwards", back,
                        sn2mm::kZoomStopCount - 1);
            ++g_failures;
        }
        // A delta larger than the table must still land somewhere legal.
        const int big = sn2mm::cycleZoomStop(1, 9);
        if (big < 0 || big >= sn2mm::kZoomStopCount) {
            std::printf("FAIL %-46s got %d\n", "multi-step zoom stays in range", big);
            ++g_failures;
        }
    }

    // The stops must be strictly increasing: rangeMetres() is presented to the
    // player as a distance, and a table with a dip in it would make N feel like
    // it skipped a level. Checked here rather than trusted, because the table is
    // the kind of thing that gets edited by hand later.
    {
        for (int i = 1; i < sn2mm::kZoomStopCount; ++i) {
            if (!(sn2mm::kZoomStopsMetres[i] > sn2mm::kZoomStopsMetres[i - 1])) {
                std::printf("FAIL %-46s at index %d\n", "zoom stops strictly increase", i);
                ++g_failures;
            }
        }
        // The first stop has to be bigger than the disc's own dot size, or the
        // whole range collapses into a few pixels; and the last has to match the
        // marker scanner's cull radius, or markers are scanned that no zoom can
        // ever show.
        sn2mm::Config cfg;
        cfg.zoomStop = 0;
        checkNear("tightest zoom is usable", cfg.rangeMetres(), 80.0, 1e-6);
        cfg.zoomStop = sn2mm::kZoomStopCount - 1;
        checkNear("widest zoom matches the 400 m cull", cfg.rangeMetres(), 400.0, 1e-6);
    }

    // discToWorld is the inverse of worldToDisc, and it exists for the click
    // path: a click on the disc has to become a world position. Round-tripping is
    // the only check that catches the one failure that actually ships - a
    // transposed rotation, which mirrors the map and reports a point the right
    // distance away on the wrong side. That looks perfectly correct in isolation,
    // so it is checked at several headings where a mirror cannot coincide with
    // the truth.
    {
        const double headings[] = {0.0, 45.0, 90.0, 137.0, 180.0, 270.0, 351.0};
        const double offsets[][2] = {{0.0, -50.0}, {50.0, 0.0}, {0.0, 50.0},
                                     {-50.0, 0.0}, {30.0, -40.0}, {-12.5, 71.0}};
        for (double compass : headings) {
            const double h = headingForCompass(compass);
            for (const auto& off : offsets) {
                const double dx = off[0];
                const double dy = off[1];
                float px = 0.0f;
                float py = 0.0f;
                sn2mm::worldToDisc(dx, dy, h, 100.0, &px, &py);
                double bx = 0.0;
                double by = 0.0;
                sn2mm::discToWorld(px, py, h, 100.0, &bx, &by);
                checkNear("discToWorld round-trips X", bx, dx, 1e-2);
                checkNear("discToWorld round-trips Y", by, dy, 1e-2);
            }
        }

        // Concretely at the north-facing heading, so a failure reads as a bug and
        // not as an arithmetic tolerance problem: screen up is world -Y (north),
        // screen right is +X (east). The scale here is 100 px per metre, so 25 px
        // off centre is a quarter of a metre - quoting 25 m would only pass if the
        // scale were silently ignored, which is exactly the bug this pins.
        double bx = 0.0;
        double by = 0.0;
        sn2mm::discToWorld(0.0, -2500.0, headingForCompass(0.0), 100.0, &bx, &by);
        checkNear("screen up -> world north", bx, 0.0, 1e-6);
        checkNear("screen up -> world -Y", by, -25.0, 1e-6);
        sn2mm::discToWorld(2500.0, 0.0, headingForCompass(0.0), 100.0, &bx, &by);
        checkNear("screen right -> world east", bx, 25.0, 1e-6);
        checkNear("screen right -> no world Y", by, 0.0, 1e-6);
        // A quarter metre is not a rounding artifact: the scale really is applied.
        sn2mm::discToWorld(0.0, -25.0, headingForCompass(0.0), 100.0, &bx, &by);
        checkNear("25 px at 100 px/m is 0.25 m", by, -0.25, 1e-9);

        // A zero scale must not divide by zero into infinity; it returns 0, which
        // callers treat as "no mapping" alongside insideDisc() being false.
        sn2mm::discToWorld(10.0, 10.0, 0.0, 0.0, &bx, &by);
        checkNear("zero scale gives finite X", bx, 0.0, 1e-9);
        checkNear("zero scale gives finite Y", by, 0.0, 1e-9);
    }

    // The click test itself. Inclusive rim on purpose: markers clamp to radius -
    // 1.5, so a click on the outermost ring has to count as inside or that ring is
    // dead.
    {
        if (!sn2mm::insideDisc(0.0, 0.0, 100.0)) {
            std::printf("FAIL %-46s centre rejected\n", "insideDisc centre");
            ++g_failures;
        }
        if (!sn2mm::insideDisc(0.0, -99.5, 100.0)) {
            std::printf("FAIL %-46s rim rejected\n", "insideDisc just inside rim");
            ++g_failures;
        }
        if (!sn2mm::insideDisc(100.0, 0.0, 100.0)) {
            std::printf("FAIL %-46s exact rim rejected\n", "insideDisc exactly on rim");
            ++g_failures;
        }
        if (sn2mm::insideDisc(0.0, -101.0, 100.0)) {
            std::printf("FAIL %-46s outside accepted\n", "insideDisc just outside rim");
            ++g_failures;
        }
        // Corners of the bounding box are outside the disc: this is the check that
        // separates a real disc hit test from a rect one, which would light up the
        // whole square and make clicks land on empty water.
        if (sn2mm::insideDisc(80.0, 80.0, 100.0)) {
            std::printf("FAIL %-46s box corner accepted\n", "insideDisc box corner");
            ++g_failures;
        }
        if (sn2mm::insideDisc(5.0, 5.0, 0.0)) {
            std::printf("FAIL %-46s zero radius accepted\n", "insideDisc zero radius");
            ++g_failures;
        }
    }

    // The fullscreen map's projection. This is the block that did not exist when
    // the map shipped mirrored: eight tests passed while walking north moved the
    // player's dot *down*, because the sampler, the markers and the arrow all
    // shared the one wrong sign and so flipped together. Nothing contradicted
    // anything. The only way to catch that is to pin the sign against the
    // measured world, which is what these do: north is -Y, so north has to be up.
    {
        constexpr double kCentre = 1000.0;  // cm
        constexpr double kScreenC = 400.0;  // px
        constexpr double kPxPerCm = 0.01;   // 100 cm (1 m) per px

        float x = 0.0f;
        float y = 0.0f;

        // Walk 10 m north of the centre. North is -Y, so yCm drops; on a north-up
        // map the dot must rise, i.e. screen Y must drop too.
        sn2mm::mapWorldToScreen(kCentre, kCentre - 1000.0, kCentre, kCentre, kPxPerCm, kScreenC,
                                kScreenC, &x, &y);
        checkNear("10 m north keeps X", x, kScreenC, 1e-6);
        checkNear("10 m north moves the dot up", y, kScreenC - 10.0, 1e-9);

        // 10 m south is the mirror image, and the two must straddle the centre.
        sn2mm::mapWorldToScreen(kCentre, kCentre + 1000.0, kCentre, kCentre, kPxPerCm, kScreenC,
                                kScreenC, &x, &y);
        checkNear("10 m south moves the dot down", y, kScreenC + 10.0, 1e-9);

        // East is +X and is not mirrored. A mirror here would be a different bug
        // (the wiki raster and the world share a handedness) but it is one line
        // away from the sign this block exists for, so it is pinned too.
        sn2mm::mapWorldToScreen(kCentre + 1000.0, kCentre, kCentre, kCentre, kPxPerCm, kScreenC,
                                kScreenC, &x, &y);
        checkNear("10 m east moves the dot right", x, kScreenC + 10.0, 1e-9);
        checkNear("10 m east keeps Y", y, kScreenC, 1e-6);

        // North-east must land up *and* right: the two signs are independent, and
        // a fix that negated both would pass the single-axis checks above.
        sn2mm::mapWorldToScreen(kCentre + 1000.0, kCentre - 1000.0, kCentre, kCentre, kPxPerCm,
                                kScreenC, kScreenC, &x, &y);
        checkNear("north-east is up-right (X)", x, kScreenC + 10.0, 1e-9);
        checkNear("north-east is up-right (Y)", y, kScreenC - 10.0, 1e-9);

        // Round trip. The click path uses the inverse, and a pair that does not
        // round-trip puts marks where the cursor is not - which looks like a
        // different bug from a mirrored map, but is the same disagreement.
        double wx = 0.0;
        double wy = 0.0;
        sn2mm::mapWorldToScreen(-330000.0, 470000.0, kCentre, kCentre, kPxPerCm, kScreenC,
                                kScreenC, &x, &y);
        sn2mm::mapScreenToWorld(static_cast<double>(x), static_cast<double>(y), kCentre, kCentre,
                                1.0 / kPxPerCm, kScreenC, kScreenC, &wx, &wy);
        checkNear("round trip X", wx, -330000.0, 1e-3);
        checkNear("round trip Y", wy, 470000.0, 1e-3);

        // A click above the centre is a click *north* of it. This is the assertion
        // that would have failed on the shipped build, and the one a player hits
        // first: "I clicked there and it put the mark somewhere else".
        sn2mm::mapScreenToWorld(kScreenC, kScreenC - 10.0, kCentre, kCentre, 1.0 / kPxPerCm,
                                kScreenC, kScreenC, &wx, &wy);
        checkNear("click above centre is north", wy, kCentre - 1000.0, 1e-9);

        // Zoom must not flip anything: a tiny pxPerCm is a wide view, a large one a
        // close view, and north stays up at both ends of the clamp.
        for (double pxPerCm : {0.0005, 0.02}) {
            sn2mm::mapWorldToScreen(kCentre, kCentre - 1000.0, kCentre, kCentre, pxPerCm,
                                    kScreenC, kScreenC, &x, &y);
            if (!(y < kScreenC)) {
                std::printf("FAIL %-46s y %.3f not above centre at pxPerCm %.4f\n",
                            "north stays up at any zoom", static_cast<double>(y), pxPerCm);
                ++g_failures;
            }
        }
    }

    // --- bearing to a target ------------------------------------------------
    // The third place "which way is north" lives. North is world -Y, so a point
    // due north of the origin has to read 000, not 090 - and the whole point of
    // having this as a function is that a quarter-turn slip here still prints a
    // perfectly plausible bearing.
    {
        const double kDeg = 180.0 / kPi;
        (void)kDeg;
        checkNear("bearing due north", sn2mm::bearingDegrees(0.0, 0.0, 0.0, -100.0), 0.0, 1e-6);
        checkNear("bearing due east", sn2mm::bearingDegrees(0.0, 0.0, 100.0, 0.0), 90.0, 1e-6);
        checkNear("bearing due south", sn2mm::bearingDegrees(0.0, 0.0, 0.0, 100.0), 180.0, 1e-6);
        checkNear("bearing due west", sn2mm::bearingDegrees(0.0, 0.0, -100.0, 0.0), 270.0, 1e-6);
        checkNear("bearing north-east", sn2mm::bearingDegrees(0.0, 0.0, 100.0, -100.0), 45.0,
                  1e-6);
        checkNear("bearing north-west", sn2mm::bearingDegrees(0.0, 0.0, -100.0, -100.0), 315.0,
                  1e-6);
        // Wraps: a target just west of north must be 359, not -1.
        const double wrapped = sn2mm::bearingDegrees(0.0, 0.0, -1.0, -100.0);
        if (!(wrapped > 359.0 && wrapped < 360.0)) {
            std::printf("FAIL %-46s got %.4f\n", "bearing just west of north wraps", wrapped);
            ++g_failures;
        }
        // A target at the origin is a degenerate case, not a crash.
        checkNear("bearing to yourself", sn2mm::bearingDegrees(5.0, 5.0, 5.0, 5.0), 0.0, 1e-6);
        // The origin argument order matters: swapping from and to must give the
        // reciprocal bearing, which is the check a (dx, dy) / (dy, dx) mistake
        // fails immediately.
        checkNear("bearing is reciprocal", sn2mm::bearingDegrees(100.0, -100.0, 0.0, 0.0), 225.0,
                  1e-6);
    }

    // --- the readout that goes on the map's strip ---------------------------
    // Distances are horizontal and in metres, and the nearest marker wins
    // regardless of kind - the strip answers "what is closest to me", and a base
    // at 30 m is more urgent than a beacon at 300 m.
    {
        sn2mm::Marker markers[3];
        // 300 m north, 30 m east, 400 m south.
        markers[0].location = {0.0, -30000.0, 0.0};
        markers[0].kind = sn2mm::MarkerKind::Beacon;
        markers[1].location = {3000.0, 0.0, 0.0};
        markers[1].kind = sn2mm::MarkerKind::Base;
        markers[2].location = {0.0, 40000.0, 0.0};
        markers[2].kind = sn2mm::MarkerKind::Vehicle;

        const sn2mm::BearingReadout near =
            sn2mm::nearestMarkerReadout(markers, 3, 0.0, 0.0);
        if (!near.valid) {
            std::printf("FAIL %-46s readout came back invalid\n", "nearest marker found");
            ++g_failures;
        }
        if (near.markerIndex != 1) {
            std::printf("FAIL %-46s got %d  want 1\n", "nearest marker is the 30 m base",
                        near.markerIndex);
            ++g_failures;
        }
        checkNear("nearest marker distance", near.distanceMetres, 30.0, 1e-6);
        checkNear("nearest marker bearing", near.bearingDeg, 90.0, 1e-6);
        if (near.kind != sn2mm::MarkerKind::Base) {
            std::printf("FAIL %-46s kind did not follow the nearest one\n", "nearest kind");
            ++g_failures;
        }

        // Distances are measured from the origin passed in, not from the scan
        // origin the markers were collected around: the player moves between
        // scans, and a stale distance is the bug this signature prevents.
        const sn2mm::BearingReadout moved =
            sn2mm::nearestMarkerReadout(markers, 3, 0.0, -30000.0);
        if (moved.markerIndex != 0) {
            std::printf("FAIL %-46s got %d  want 0\n", "moving changes which marker is nearest",
                        moved.markerIndex);
            ++g_failures;
        }
        checkNear("standing on the beacon is zero metres", moved.distanceMetres, 0.0, 1e-6);

        // Empty input is a valid state (nothing scanned yet), not a crash.
        if (sn2mm::nearestMarkerReadout(nullptr, 0, 0.0, 0.0).valid) {
            std::printf("FAIL %-46s empty snapshot reported a target\n", "no markers");
            ++g_failures;
        }

        // The strip honours the same layer switches as the map. A teammate sits
        // 10 m away here, closer than the 30 m base: with its layer off the line
        // must skip it and name the base, or it points at something the player
        // cannot see anywhere on the map.
        sn2mm::Marker withMate[4];
        withMate[0] = markers[0];
        withMate[1] = markers[1];
        withMate[2] = markers[2];
        withMate[3].location = {0.0, -1000.0, 0.0};
        withMate[3].kind = sn2mm::MarkerKind::Teammate;

        sn2mm::MarkerKindFilter all;
        const sn2mm::BearingReadout unfiltered =
            sn2mm::nearestMarkerReadout(withMate, 4, 0.0, 0.0, &all);
        if (unfiltered.markerIndex != 3) {
            std::printf("FAIL %-46s got %d  want 3\n", "teammate is nearest when shown",
                        unfiltered.markerIndex);
            ++g_failures;
        }

        sn2mm::MarkerKindFilter noMates;
        noMates.show[static_cast<int>(sn2mm::MarkerKind::Teammate)] = false;
        const sn2mm::BearingReadout hidden =
            sn2mm::nearestMarkerReadout(withMate, 4, 0.0, 0.0, &noMates);
        if (hidden.markerIndex != 1) {
            std::printf("FAIL %-46s got %d  want 1\n", "a hidden layer is not the nearest",
                        hidden.markerIndex);
            ++g_failures;
        }

        // Hiding every layer leaves nothing to report, which is a different
        // answer from "nothing is in range" only to the eye - both draw the
        // same line - so it must not fall through to an unfiltered result.
        sn2mm::MarkerKindFilter none;
        for (int i = 0; i < sn2mm::kMarkerKindCount; ++i) {
            none.show[i] = false;
        }
        if (sn2mm::nearestMarkerReadout(withMate, 4, 0.0, 0.0, &none).valid) {
            std::printf("FAIL %-46s every layer off still reported a target\n",
                        "all layers hidden");
            ++g_failures;
        }

        // A kind added in a future build must not be silently filtered out by a
        // table that predates it.
        checkNear("unknown kind passes the filter",
                  sn2mm::MarkerKindFilter().allows(static_cast<sn2mm::MarkerKind>(42)) ? 1.0 : 0.0,
                  1.0, 1e-9);
    }

    // A user mark readout is the same arithmetic, and is what the strip shows
    // when the player has selected one of their own pins.
    {
        const sn2mm::BearingReadout own = sn2mm::pointReadout(0.0, 0.0, 0.0, -25000.0);
        checkNear("own mark distance", own.distanceMetres, 250.0, 1e-6);
        checkNear("own mark bearing", own.bearingDeg, 0.0, 1e-6);
        if (own.markerIndex != -1) {
            std::printf("FAIL %-46s own mark claimed a snapshot index\n", "own mark index");
            ++g_failures;
        }
    }

    // --- segment clipping --------------------------------------------------
    // The trail is kilometres long on a disc a few hundred metres across, so
    // every segment that matters is clipped. A clip that returns the wrong
    // endpoints draws a line that starts at the rim but ends somewhere else,
    // which looks like a marker trail pointing at nothing.
    {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;

        // Fully inside: unchanged.
        if (!sn2mm::clipSegmentToDisc(-10.0, 0.0, 10.0, 0.0, 100.0, &x0, &y0, &x1, &y1)) {
            std::printf("FAIL %-46s inside segment was dropped\n", "clip inside");
            ++g_failures;
        }
        checkNear("clip inside x0", x0, -10.0, 1e-4);
        checkNear("clip inside x1", x1, 10.0, 1e-4);

        // Straddling: both ends pulled onto the rim, at radius 100.
        if (!sn2mm::clipSegmentToDisc(-200.0, 0.0, 200.0, 0.0, 100.0, &x0, &y0, &x1, &y1)) {
            std::printf("FAIL %-46s straddling segment was dropped\n", "clip straddle");
            ++g_failures;
        }
        checkNear("clip straddle x0", x0, -100.0, 1e-3);
        checkNear("clip straddle x1", x1, 100.0, 1e-3);
        checkNear("clip straddle y0", y0, 0.0, 1e-3);

        // Entirely outside, no crossing: dropped.
        if (sn2mm::clipSegmentToDisc(200.0, 200.0, 300.0, 300.0, 100.0, &x0, &y0, &x1, &y1)) {
            std::printf("FAIL %-46s far segment was kept\n", "clip far");
            ++g_failures;
        }

        // One end inside, one outside: the outside end is the only one moved.
        if (!sn2mm::clipSegmentToDisc(0.0, 0.0, 400.0, 0.0, 100.0, &x0, &y0, &x1, &y1)) {
            std::printf("FAIL %-46s half-out segment was dropped\n", "clip half out");
            ++g_failures;
        }
        checkNear("clip half out x0", x0, 0.0, 1e-3);
        checkNear("clip half out x1", x1, 100.0, 1e-3);

        // A chord that misses the centre: the crossings are not at +/- radius.
        if (!sn2mm::clipSegmentToDisc(-200.0, 50.0, 200.0, 50.0, 100.0, &x0, &y0, &x1, &y1)) {
            std::printf("FAIL %-46s chord was dropped\n", "clip chord");
            ++g_failures;
        }
        checkNear("clip chord x0", x0, -86.6025, 1e-3);
        checkNear("clip chord x1", x1, 86.6025, 1e-3);
        checkNear("clip chord y", y0, 50.0, 1e-3);
    }

    // The big map clips to a rectangle instead, because its view is one.
    {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        if (!sn2mm::clipSegmentToRect(-50.0, 50.0, 150.0, 50.0, 0.0, 0.0, 100.0, 100.0, &x0, &y0,
                                      &x1, &y1)) {
            std::printf("FAIL %-46s straddling segment was dropped\n", "rect straddle");
            ++g_failures;
        }
        checkNear("rect straddle x0", x0, 0.0, 1e-4);
        checkNear("rect straddle x1", x1, 100.0, 1e-4);

        if (sn2mm::clipSegmentToRect(-50.0, -50.0, -10.0, -10.0, 0.0, 0.0, 100.0, 100.0, &x0, &y0,
                                     &x1, &y1)) {
            std::printf("FAIL %-46s outside segment was kept\n", "rect outside");
            ++g_failures;
        }

        // A segment parallel to an edge and outside the slab must be dropped,
        // not divided by zero.
        if (sn2mm::clipSegmentToRect(-50.0, -5.0, 150.0, -5.0, 0.0, 0.0, 100.0, 100.0, &x0, &y0,
                                     &x1, &y1)) {
            std::printf("FAIL %-46s parallel-outside segment was kept\n", "rect parallel");
            ++g_failures;
        }
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all geom checks passed\n");
    return 0;
}
