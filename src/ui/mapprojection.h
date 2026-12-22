// mapprojection.h - world <-> fullscreen-map screen, in one place.
//
// Compass 0 moved the player 104.6 m along -Y, compass 90 along +X.
// The Wiki standard map's gameToWikiLatLng followed by its Leaflet CRS
// also puts smaller Y at the top. Screen and world axes therefore agree.
#pragma once

#include <cmath>

namespace sn2mm {

// World cm -> screen px.
//
// `screenCx/screenCy` is the screen position of the panel's centre, and
// `pxPerCm` converts world centimetres to screen pixels. Passing the centre
// rather than the panel rect keeps this usable from the hit test, which has no
// rect.
inline void mapWorldToScreen(double xCm, double yCm, double centreX, double centreY,
                             double pxPerCm, double screenCx, double screenCy, float* outX,
                             float* outY) {
    *outX = static_cast<float>(screenCx + (xCm - centreX) * pxPerCm);
    *outY = static_cast<float>(screenCy + (yCm - centreY) * pxPerCm);
}

// Screen px -> world cm. The exact inverse of the above; `cmPerPx` is
// 1 / pxPerCm, kept as its own parameter so the caller does not divide per click.
inline void mapScreenToWorld(double screenX, double screenY, double centreX, double centreY,
                             double cmPerPx, double screenCx, double screenCy, double* outX,
                             double* outY) {
    *outX = centreX + (screenX - screenCx) * cmPerPx;
    *outY = centreY + (screenY - screenCy) * cmPerPx;
}

// Use the same projection for arrow vertices. The radius is in screen
// pixels, independent of zoom. Heading is atan2(forward.Y, forward.X).
inline void mapArrowPoint(float x, float y, double heading, double radius, float* outX,
                          float* outY) {
    mapWorldToScreen(std::cos(heading), std::sin(heading), 0.0, 0.0, radius, x, y, outX, outY);
}

// Keep the world point under the press at the current cursor position.
inline void mapDragCentre(double startX, double startY, double pressX, double pressY,
                          double cursorX, double cursorY, double cmPerPx, double* outX,
                          double* outY) {
    mapScreenToWorld(pressX, pressY, startX, startY, cmPerPx, cursorX, cursorY, outX, outY);
}

}  // namespace sn2mm
