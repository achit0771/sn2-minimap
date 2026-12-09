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

#include "ui/geom.h"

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

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all geom checks passed\n");
    return 0;
}
