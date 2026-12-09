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

}  // namespace sn2mm
