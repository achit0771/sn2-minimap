// mapprojection.h - world <-> fullscreen-map screen, in one place.
//
// The fullscreen map is south-up to match the wiki map as displayed (the wiki
// raster itself is south-up: row 0 is the south edge). North is still world -Y
// (measured: walking compass 0 for 104.6 m moved the player by dY = -104.60,
// compass 90 moved it by dX = +51.4), and east is +X.
//
// Screen Y grows downward, and south is +Y. South-up puts south at the top, so
// the screen Y term is *subtracted* from the centre: world Y larger (south)
// yields smaller screen Y. The inverse subtracts too. Both directions live here
// so a change cannot leave the drawing and the hit test disagreeing.
#pragma once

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
    *outY = static_cast<float>(screenCy - (yCm - centreY) * pxPerCm);
}

// Screen px -> world cm. The exact inverse of the above; `cmPerPx` is
// 1 / pxPerCm, kept as its own parameter so the caller does not divide per click.
inline void mapScreenToWorld(double screenX, double screenY, double centreX, double centreY,
                             double cmPerPx, double screenCx, double screenCy, double* outX,
                             double* outY) {
    *outX = centreX + (screenX - screenCx) * cmPerPx;
    *outY = centreY - (screenY - screenCy) * cmPerPx;
}

}  // namespace sn2mm
