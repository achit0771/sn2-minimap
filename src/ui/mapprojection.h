// mapprojection.h - world <-> fullscreen-map screen, in one place.
//
// Written after the fullscreen map shipped mirrored north-south. The projection
// assumed north was +Y and drew +Y upward; the measured world says north is -Y
// (PLAN.md, "Which way is north": walking compass 0 for 104.6 m moved the player
// by dY = -104.60, compass 90 moved it by dX = +51.4). East is +X, north is -Y.
//
// What made that bug survive eight passing tests is worth stating here, because
// the shape recurs: the basemap sampler, the marker layer and the player arrow
// all went through the same wrong sign, so they flipped *together* and every
// relative position on the map stayed correct. Nothing self-contradicted. Only a
// test that pins the sign against the measured world can see it, which is why
// tools/test_geom.cpp now walks a player north and asserts the dot moves up.
//
// Screen Y grows downward. North is -Y, so north-up means screen Y must grow as
// world Y grows: the Y term is *added*, not subtracted. That is the single sign
// this header exists to hold, and both directions live here so a change cannot
// leave the drawing and the hit test disagreeing - a click that lands on the
// wrong place is the same bug wearing a different hat.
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

}  // namespace sn2mm
