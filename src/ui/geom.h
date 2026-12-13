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

// Compass bearing from one world point to another, in degrees, 0 = north,
// increasing clockwise. North is world -Y (measured, see PLAN.md §3.3), so the
// argument order in atan2 is (east, north) = (dx, -dy) rather than the
// textbook (dy, dx).
//
// Written as a function because this is the third place the "which way is
// north" convention appears, and the previous two were each wrong once. A
// bearing that is 90 degrees out still looks like a bearing.
inline double bearingDegrees(double fromX, double fromY, double toX, double toY) {
    const double dx = toX - fromX;
    const double dy = toY - fromY;
    // Standing exactly on the target has no direction, and the arithmetic here
    // does not degrade gracefully: dy is +0.0, so -dy is -0.0, and atan2(+0, -0)
    // is pi - the readout would claim the thing under your feet is due south.
    // Caught by the unit test, not by looking at the map.
    if (dx == 0.0 && dy == 0.0) {
        return 0.0;
    }
    double deg = std::atan2(dx, -dy) * (180.0 / 3.14159265358979323846);
    deg = std::fmod(deg, 360.0);
    if (deg < 0.0) {
        deg += 360.0;
    }
    return deg;
}

// Where a marker goes on the disc, and whether it goes there at all.
//
// `metresPerRadius` is how far the rim is: Config::rangeMetres. Offsets are in
// metres, so the conversion to pixels happens exactly once, here, rather than
// being folded into the caller's scale factor - two places multiplying by the
// same constant is how a marker ends up at the wrong distance from the centre
// while still looking "about right".
//
// Markers beyond the rim are clamped onto it instead of vanishing. That is the
// difference between a minimap and a radar: a base 400 m north is still worth a
// dot on the rim telling you to go north, especially in a game where the disc
// only covers 150 m.
struct MarkerPlacement {
    float x = 0.0f;    // screen offset from the disc centre
    float y = 0.0f;
    bool onRim = false;  // true when clamped, so the caller can draw it hollow
};

inline MarkerPlacement placeMarker(double dxMetres, double dyMetres, double heading,
                                   double radiusPx, double metresPerRadius, bool clampToRim) {
    MarkerPlacement out;
    const double metres = std::sqrt(dxMetres * dxMetres + dyMetres * dyMetres);
    // The whole disc is `radiusPx` wide at `metresPerRadius` metres, so one
    // metre is radiusPx / metresPerRadius pixels.
    const double pxPerMetre = metresPerRadius > 0.0 ? radiusPx / metresPerRadius : 0.0;

    float ux = 0.0f;
    float uy = 0.0f;
    worldToDisc(dxMetres, dyMetres, heading, pxPerMetre, &ux, &uy);

    // "Inside" is decided in metres, not in pixels. Deciding it on the pixel
    // length needs a fudge factor for rounding, and any fudge factor makes
    // markers that are genuinely inside the range get reported as clamped -
    // they would then be drawn hollow, claiming a distance they do not have.
    // Comparing the distance the caller already has avoids the question.
    if (metres <= metresPerRadius) {
        out.x = ux;
        out.y = uy;
        out.onRim = false;
        return out;
    }
    if (!clampToRim) {
        // Sentinel: markerVisible() reports it hidden. Keeping this explicit
        // rather than adding a bool avoids a third out-parameter.
        out.x = 0.0f;
        out.y = 0.0f;
        out.onRim = true;
        return out;
    }
    // Normalise the already-projected pixel vector and scale it to just inside
    // the rim, so a dot of any radius stays on the disc instead of straddling
    // its border. Normalising in pixel space rather than re-deriving from the
    // metre offsets keeps this identical to the unclamped direction, which is
    // the property the caller depends on.
    //
    // No zero-length guard is needed: reaching here means metres > rangeMetres,
    // so the offset is non-zero and so is its projection.
    const double limit = radiusPx - 1.5;
    const double lenPx = std::sqrt(static_cast<double>(ux) * ux + static_cast<double>(uy) * uy);
    const double f = lenPx > 1e-9 ? limit / lenPx : 0.0;
    out.x = static_cast<float>(ux * f);
    out.y = static_cast<float>(uy * f);
    out.onRim = true;
    return out;
}

// Whether placeMarker()'s result should be drawn. Separate because `onRim` also
// means "clamped", and the caller needs to tell "clamped, draw hollow" from
// "off the map, drop".
inline bool markerVisible(const MarkerPlacement& p, bool clampToRim) {
    return clampToRim || !p.onRim;
}

// Disc-space offset -> world-space offset, in metres. The exact inverse of
// worldToDisc(), which is what makes a click on the disc into a position in the
// world.
//
// Written as its own function rather than by inverting the rotation inline at the
// call site: the click path is the one place where a transposed rotation still
// looks plausible - a wrong handedness mirrors the map, so clicking a beacon
// would report a point the same distance away on the other side - and a mirrored
// answer is indistinguishable from a correct one without a test.
//
// `pxPerMetre` is radiusPx / metresPerRadius, the same scale placeMarker() uses.
inline void discToWorld(double px, double py, double heading, double pxPerMetre, double* outDx,
                        double* outDy) {
    const double c = std::cos(heading);
    const double s = std::sin(heading);
    // Undo the screen axes first: right was +X, ahead was -Y.
    const double right = px;
    const double ahead = -py;
    const double scale = pxPerMetre != 0.0 ? 1.0 / pxPerMetre : 0.0;
    const double rightM = right * scale;
    const double aheadM = ahead * scale;
    // Then the rotation, which is the transpose of worldToDisc's.
    *outDx = c * aheadM - s * rightM;
    *outDy = s * aheadM + c * rightM;
}

// Is a screen offset from the disc centre inside the disc?
//
// The rim is inclusive: a marker clamped to the rim is at radius - 1.5, and a
// click exactly on the border reads as "on the map" to a player, so excluding it
// would make the outermost pixel ring dead for no reason.
inline bool insideDisc(double px, double py, double radiusPx) {
    const double limit = radiusPx > 0.0 ? radiusPx : 0.0;
    return px * px + py * py <= limit * limit;
}

}  // namespace sn2mm
