// bearing.h - "which way do I turn and how far", for the big map's status strip.
//
// The disc already answers "where am I": heading, depth, coordinates. This
// answers the other question, the one a player actually opens the map for: the
// bearing and distance to something they are trying to reach.
//
// Two sources, in this order: the mark the player selected on the map (it is the
// thing they just pointed at), and failing that the nearest game marker (beacon,
// vehicle, base). "Nearest" rather than "the one under the cursor" because the
// strip has to read the same way whether or not the mouse is over the panel.
//
// Distances are horizontal, like every other distance in this mod: the map is the
// world's XY plane, and a beacon 400 m north is 400 m away even if it is 60 m
// deeper. A 3D distance here would disagree with the distance on the disc's own
// labels, and two numbers for the same thing is worse than one approximate one.
#pragma once

#include <cmath>

#include "game/markers.h"
#include "ui/geom.h"

namespace sn2mm {

struct BearingReadout {
    bool valid = false;
    double bearingDeg = 0.0;      // 0 = north, increasing clockwise
    double distanceMetres = 0.0;  // horizontal, from the given origin
    int markerIndex = -1;         // index into the snapshot, or -1 for a user mark
    MarkerKind kind = MarkerKind::Beacon;
};

// Nearest marker of any kind. Distances are recomputed from the origin rather
// than read from Marker::distanceMetres: that field was measured when the scan
// ran, and the player has moved since.
inline BearingReadout nearestMarkerReadout(const Marker* markers, int count, double fromXCm,
                                           double fromYCm) {
    BearingReadout out;
    if (markers == nullptr || count <= 0) {
        return out;
    }
    double bestSquared = 0.0;
    int bestIndex = -1;
    for (int i = 0; i < count; ++i) {
        const double dx = markers[i].location.X - fromXCm;
        const double dy = markers[i].location.Y - fromYCm;
        const double squared = dx * dx + dy * dy;
        if (bestIndex < 0 || squared < bestSquared) {
            bestSquared = squared;
            bestIndex = i;
        }
    }
    if (bestIndex < 0) {
        return out;
    }
    out.valid = true;
    out.markerIndex = bestIndex;
    out.kind = markers[bestIndex].kind;
    out.distanceMetres = std::sqrt(bestSquared) / 100.0;
    out.bearingDeg = bearingDegrees(fromXCm, fromYCm, markers[bestIndex].location.X,
                                    markers[bestIndex].location.Y);
    return out;
}

// The same readout for one of the player's own marks, which live in
// UserMarkStore rather than in the marker snapshot.
inline BearingReadout pointReadout(double fromXCm, double fromYCm, double toXCm, double toYCm) {
    BearingReadout out;
    out.valid = true;
    out.markerIndex = -1;
    const double dx = toXCm - fromXCm;
    const double dy = toYCm - fromYCm;
    out.distanceMetres = std::sqrt(dx * dx + dy * dy) / 100.0;
    out.bearingDeg = bearingDegrees(fromXCm, fromYCm, toXCm, toYCm);
    return out;
}

// The three kinds as the strip prints them. Lowercase on purpose: the line also
// carries a distance and a bearing, and capitalised words there read as another
// key hint.
inline const char* markerKindName(MarkerKind kind) {
    switch (kind) {
        case MarkerKind::Beacon:
            return "beacon";
        case MarkerKind::Vehicle:
            return "vehicle";
        case MarkerKind::Base:
            return "base";
    }
    return "marker";
}

}  // namespace sn2mm
