// geom.h - pure geometry for the minimap disc.
//
// Deliberately free of game and render dependencies so it can be unit tested
// outside the game. This is where the map-plane math lives, and that math has
// already been wrong once in a way a screenshot could not catch.
#pragma once

#include <cmath>

namespace sn2mm {

// World-space offset -> disc-space offset, rotated so the player always faces
// up. "Forward" is -Y on screen, which is what players expect from a minimap.
//
// The map plane is world XY, not XZ. UE keeps Z as the vertical axis, and the
// game's own telemetry confirms it: diving takes Z from 2.4 to -13.8 while the
// forward vector's Z component stays 0.00. Feeding Z into a horizontal axis
// makes the disc swing wildly as the player changes depth.
//
// `heading` is radians, defined as atan2(forward.Y, forward.X) - see
// game.h. It is NOT a compass bearing: compass 0 (north) is heading -pi/2,
// because north is world -Y.
//
// UE's planar basis is forward = (cos h, sin h), right = (-sin h, cos h), so the
// offset splits into ahead and right components by a plain dot product. Getting
// this wrong is subtle: writing `ahead` into screen X and `right` into screen Y
// looks almost right near one heading and is 90 degrees out at another, which is
// exactly how the transpose bug this replaces survived a visual check.
inline void worldToDisc(double dx, double dy, double heading, double scale, float* outX,
                        float* outY) {
    const double c = std::cos(heading);
    const double s = std::sin(heading);
    const double ahead = dx * c + dy * s;
    const double right = -dx * s + dy * c;
    // Right maps to screen +X, ahead to screen -Y, so the player faces up.
    *outX = static_cast<float>(right * scale);
    *outY = static_cast<float>(-ahead * scale);
}

// Internal heading (radians, atan2(forward.Y, forward.X)) -> compass bearing in
// degrees, 0 = north, increasing clockwise. The two differ by a quarter turn
// because north is world -Y, not +X: heading 0 points east, which is compass
// 90. Written as a function rather than an expression in the drawing code so
// the convention can be pinned by a test - the old disc transform was wrong for
// exactly as long as its convention lived only in a comment.
inline double compassDegrees(double heading) {
    double deg = heading * (180.0 / 3.14159265358979323846) + 90.0;
    deg = std::fmod(deg, 360.0);
    if (deg < 0.0) {
        deg += 360.0;
    }
    return deg;
}

// 16-point compass name for a bearing. "N", "NNE", "NE", ... Anything outside
// 0..360 is wrapped first, so a caller cannot produce a bad index.
inline const char* compassPoint(double bearingDeg) {
    static const char* const kPoints[16] = {"N",  "NNE", "NE",  "ENE", "E",  "ESE", "SE",  "SSE",
                                           "S",  "SSW", "SW",  "WSW", "W",  "WNW", "NW",  "NNW"};
    double deg = std::fmod(bearingDeg, 360.0);
    if (deg < 0.0) {
        deg += 360.0;
    }
    // +0.5 then floor is round-half-up on the 22.5 degree sectors.
    int index = static_cast<int>(deg / 22.5 + 0.5) % 16;
    return kPoints[index];
}

// Bearing rounded to whole degrees and wrapped to [0, 360). Rounding before
// wrapping matters: 359.7 degrees rounds to 360, which must print as 000, and a
// naive "%03.0f" over the fractional bearing would print the non-normalised
// "360" instead.
inline int compassBearingInt(double heading) {
    return static_cast<int>(compassDegrees(heading) + 0.5) % 360;
}

}  // namespace sn2mm
