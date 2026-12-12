// terrain_draw.h - paints the sea floor inside the disc.
//
// Separate from minimap.cpp because it is a self-contained slab of work with
// its own indexing (world cell grid -> rotated disc pixels) and its own clipping
// problem, and because the rest of the disc does not need to know that a terrain
// layer exists at all.
//
// Render thread only: it reads the snapshot the game thread published and never
// touches the landscape.
#pragma once

#include "game/game.h"
#include "game/terrain.h"
#include "render/draw.h"
#include "ui/config.h"

namespace sn2mm {

// `cx`/`cy`/`radius` are the disc, in client pixels; `heading` rotates the
// bathymetry with the disc like every other layer (the map is heading-up),
// `surfaceZCm` is the water surface's world Z, needed to turn a seabed height
// into a depth, and `playerZCm` is what a surface is compared against to decide
// whether it is overhead (see ceiling.h).
void drawTerrain(Painter& painter, float cx, float cy, float radius, double heading,
                 double playerXCm, double playerYCm, double playerZCm, double surfaceZCm,
                 float metresPerRadius, const TerrainSnapshot& terrain, const Config& cfg);

}  // namespace sn2mm
