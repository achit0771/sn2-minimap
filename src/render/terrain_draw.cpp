// terrain_draw.cpp - paints the sea floor inside the disc.
//
// How this is drawn, and why not one quad per terrain cell
// -------------------------------------------------------
// The obvious approach - one filled quad per heightfield cell - is 16 thousand
// quads for a 128x128 grid, most of them smaller than a pixel at the wide zoom
// stops and all of them needing a rotation and a clip against the disc. Instead
// this walks *screen* blocks of a fixed pixel size and merges horizontally
// adjacent blocks that land in the same depth band into one rectangle. A flat
// shelf or a uniform slope then costs a handful of rectangles per row instead of
// one per cell, the rotation happens once per block (a dot product, not a
// transform per vertex), and the block size is a single knob that trades detail
// for draw calls.
//
// The bands are not a compromise, they are the product: a bathymetric chart is
// read as contour bands, and banding is what makes a 40 m drop legible on a
// 160 px radius. A smooth gradient over the same range reads as mud.
//
// Unsampled cells are skipped rather than painted. The grid fills in from the
// player outward while the game runs, so the first seconds of a session have
// holes; leaving the disc's own background showing through is honest about what
// the mod knows, whereas painting those cells at depth 0 would claim a shelf
// that is not there.
#include "render/terrain_draw.h"

#include <cmath>

#include "render/ceiling.h"
#include "render/palette.h"

namespace sn2mm {

namespace {

// Screen-space block size, in pixels. At 4 px a 320 px disc has 80 blocks across,
// and the widest zoom's 8 m cell covers 3.2 px - so the block is already coarser
// than the data and going finer would add calls without adding detail. It is
// also the granularity at which the disc's rim looks ragged, which is why the rim
// blocks get the polygon treatment below.
constexpr float kBlockPx = 4.0f;

// A block is "interior" when all four corners are at least this far inside the
// rim, in pixels. The margin is bigger than the border's 2 px so a block cannot
// poke through the drawn rim.
constexpr float kRimMarginPx = 2.5f;

// Clamp a screen offset from the disc centre onto the disc.
void clampToDisc(float* x, float* y, float radius) {
    const float len2 = (*x) * (*x) + (*y) * (*y);
    const float r2 = radius * radius;
    if (len2 <= r2 || len2 <= 1.0e-6f) {
        return;
    }
    const float f = radius / std::sqrt(len2);
    *x *= f;
    *y *= f;
}

}  // namespace

TerrainCoverage drawTerrain(Painter& painter, float cx, float cy, float radius, double heading,
                            double playerXCm, double playerYCm, double playerZCm, double surfaceZCm,
                            float metresPerRadius, const TerrainSnapshot& terrain, const Config& cfg) {
    TerrainCoverage coverage;
    if (!terrain.valid || !terrain.heights || !(radius > 0.0f) || !(metresPerRadius > 0.0f)) {
        return coverage;
    }

    // World <-> disc for this frame. scale converts metres to pixels; the
    // inverse rotation is the transpose of the forward one (see geom.h), which
    // is why no matrix is involved.
    const double scale = static_cast<double>(radius) / static_cast<double>(metresPerRadius);
    const double c = std::cos(heading);
    const double s = std::sin(heading);
    const float band = cfg.terrainBandMetres;
    const bool warn = cfg.showCeilingWarn && cfg.ceilingWarnMetres > 0.0f;

    const int blocks = static_cast<int>(std::ceil(radius / kBlockPx));

    for (int by = -blocks; by < blocks; ++by) {
        const float y0 = static_cast<float>(by) * kBlockPx;
        const float y1 = y0 + kBlockPx;
        // Rows wholly outside the disc are skipped before any sampling: at the
        // top and bottom of the disc that is most of the square.
        if (y0 > radius || y1 < -radius) {
            continue;
        }

        int runBand = -1;
        float runX0 = 0.0f;
        int runBlocks = 0;
        float runDepthSum = 0.0f;
        bool runCeiling = false;

        for (int bx = -blocks; bx <= blocks; ++bx) {
            const float x0 = static_cast<float>(bx) * kBlockPx;
            const float blockCx = x0 + kBlockPx * 0.5f;
            const float blockCy = y0 + kBlockPx * 0.5f;
            const bool inDisc =
                blockCx * blockCx + blockCy * blockCy <= radius * radius;

            int thisBand = -1;
            float thisDepth = 0.0f;
            bool thisCeiling = false;
            if (inDisc && bx < blocks) {
                // Disc offset -> world offset. Forward is screen -Y and
                // starboard is screen +X, so `ahead` carries the negation.
                const double right = static_cast<double>(blockCx) / scale;
                const double ahead = -static_cast<double>(blockCy) / scale;
                const double dxMetres = ahead * c - right * s;
                const double dyMetres = ahead * s + right * c;
                const double worldX = playerXCm + dxMetres * 100.0;
                const double worldY = playerYCm + dyMetres * 100.0;

                const float height = terrainHeightAt(terrain, worldX, worldY);
                ++coverage.sampled;
                if (std::isfinite(height)) {
                    ++coverage.filled;
                    thisDepth = static_cast<float>((surfaceZCm - height) / 100.0);
                    thisBand = depthBand(thisDepth, band);
                    // A block with terrain above the player is a different kind
                    // of fact from a block without, so it cannot share a run:
                    // merging them would spread the tint across the boundary
                    // and move the edge of the overhang on screen.
                    thisCeiling = warn && ceilingOverhead(height, playerZCm, cfg.ceilingWarnMetres);
                }
            }

            if (thisBand >= 0 && thisBand == runBand && thisCeiling == runCeiling) {
                ++runBlocks;
                runDepthSum += thisDepth;
                continue;
            }
            // Flush whatever was accumulating.
            if (runBand >= 0) {
                const float rx0 = runX0;
                const float rx1 = runX0 + static_cast<float>(runBlocks) * kBlockPx;
                // The run's colour is the mean depth of its blocks, not the
                // depth of its first block: a ten-block run across a slope
                // would otherwise be painted as if it were flat at one end.
                const float depth = runBlocks > 0 ? runDepthSum / runBlocks : 0.0f;
                ImU32 colour = depthColour(depth, cfg.terrainOpacity);
                if (runCeiling) {
                    // Tinted, not replaced: the bathymetry under an overhang is
                    // still the best guess at what is down there, and covering
                    // it would hide the depth the player is trying to read.
                    colour = tintTowards(colour, cfg.colCeilingWarn, cfg.ceilingWarnTint);
                }

                const float cornersX[4] = {rx0, rx1, rx1, rx0};
                const float cornersY[4] = {y0, y0, y1, y1};
                bool interior = true;
                for (int i = 0; i < 4; ++i) {
                    const float dx = cornersX[i];
                    const float dy = cornersY[i];
                    if (dx * dx + dy * dy > (radius - kRimMarginPx) * (radius - kRimMarginPx)) {
                        interior = false;
                        break;
                    }
                }
                if (interior) {
                    painter.rectFilled(cx + rx0, cy + y0, cx + rx1, cy + y1, colour);
                } else {
                    // Rim: draw the run block by block, each clamped onto the
                    // disc. Only a couple of hundred blocks per frame reach
                    // here, so the extra polygon per block is affordable and it
                    // keeps the edge round instead of stair-stepped.
                    for (int i = 0; i < runBlocks; ++i) {
                        const float b0 = rx0 + static_cast<float>(i) * kBlockPx;
                        const float b1 = b0 + kBlockPx;
                        ImVec2 pts[4];
                        const float px[4] = {b0, b1, b1, b0};
                        const float py[4] = {y0, y0, y1, y1};
                        for (int k = 0; k < 4; ++k) {
                            float dx = px[k];
                            float dy = py[k];
                            clampToDisc(&dx, &dy, radius - 0.5f);
                            pts[k].x = cx + dx;
                            pts[k].y = cy + dy;
                        }
                        painter.convexFilled(pts, 4, colour);
                    }
                }
            }
            runBand = thisBand;
            runX0 = x0;
            runBlocks = thisBand >= 0 ? 1 : 0;
            runDepthSum = thisBand >= 0 ? thisDepth : 0.0f;
            runCeiling = thisCeiling;
        }
    }
    return coverage;
}

}  // namespace sn2mm
