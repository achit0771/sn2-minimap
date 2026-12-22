// basemapgrid.h - screen panel -> block grid of palette indices.
//
// Split out of bigmap.cpp so the real asset can be merged in a test: the bug this
// came from (the basemap painted only its top half) was a property of *this
// data*, not of the merge in the abstract. A synthetic checkerboard proves the
// merge is correct; only assets/sn2map.bin proves the rectangle count fits.
//
// Depends on MapAsset but not on ImGui, so tools/test_basemap_asset.cpp can link
// it without the game.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "render/mapasset.h"
#include "ui/mapprojection.h"

namespace sn2mm {

// Where the panel is on screen and what part of the world it shows. Mirrors the
// arithmetic in bigmap.cpp; both directions are here so a change cannot leave the
// drawing and the hit test disagreeing (they must agree, or clicks land on the
// wrong place).
struct BasemapView {
    float x0;  // panel left, screen px
    float y0;  // panel top
    float x1;  // panel right
    float y1;  // panel bottom
    double centreX;  // world cm at the panel's centre
    double centreY;
    double cmPerPx;  // world cm per screen px
};

// Screen px -> world cm, using the same inverse as the click handler.
inline void basemapScreenToWorld(const BasemapView& v, double px, double py, double* xCm,
                                 double* yCm) {
    // The anchor is the view's world centre, not the screen centre: getting this
    // wrong samples near world 0 while the view is elsewhere, every sample comes
    // back off-map, and the panel draws only its background - which looks like a
    // broken camera, not a broken sampler.
    mapScreenToWorld(px, py, v.centreX, v.centreY, v.cmPerPx,
                     (static_cast<double>(v.x0) + v.x1) * 0.5,
                     (static_cast<double>(v.y0) + v.y1) * 0.5, xCm, yCm);
}

struct BasemapQuad {
    float x0, y0, x1, y1;
    float u0, v0, u1, v1;
};

// Clip to the panel first. Recover UVs at the clipped corners through the
// same inverse used for clicks and for the fallback grid.
inline bool basemapQuad(const BasemapView& v, BasemapQuad* q) {
    const double cx = (static_cast<double>(v.x0) + v.x1) * 0.5;
    const double cy = (static_cast<double>(v.y0) + v.y1) * 0.5;
    mapWorldToScreen(kMapMinX, kMapMinY, v.centreX, v.centreY, 1.0 / v.cmPerPx, cx, cy,
                     &q->x0, &q->y0);
    mapWorldToScreen(kMapMaxX, kMapMaxY, v.centreX, v.centreY, 1.0 / v.cmPerPx, cx, cy,
                     &q->x1, &q->y1);
    q->x0 = std::max(v.x0, q->x0);
    q->y0 = std::max(v.y0, q->y0);
    q->x1 = std::min(v.x1, q->x1);
    q->y1 = std::min(v.y1, q->y1);
    if (q->x1 <= q->x0 || q->y1 <= q->y0) return false;

    double x, y;
    basemapScreenToWorld(v, q->x0, q->y0, &x, &y);
    q->u0 = static_cast<float>(mapU(x));
    q->v0 = static_cast<float>(mapV(y));
    basemapScreenToWorld(v, q->x1, q->y1, &x, &y);
    q->u1 = static_cast<float>(mapU(x));
    q->v1 = static_cast<float>(mapV(y));
    return true;
}

// Samples the panel into `grid` (row-major, cols x rows), one sample per block at
// the block's centre. off-map samples are -1.
inline void basemapFillGrid(const MapAsset& map, const BasemapView& v, double block, int mip,
                            int cols, int rows, int16_t* grid) {
    for (int j = 0; j < rows; ++j) {
        const double py = static_cast<double>(v.y0) + (j + 0.5) * block;
        const int rowBase = j * cols;
        for (int i = 0; i < cols; ++i) {
            const double px = static_cast<double>(v.x0) + (i + 0.5) * block;
            double worldX = 0.0;
            double worldY = 0.0;
            basemapScreenToWorld(v, px, py, &worldX, &worldY);
            const int index = map.sample(worldX, worldY, mip);
            grid[rowBase + i] = static_cast<int16_t>(index);
        }
    }
}

}  // namespace sn2mm
