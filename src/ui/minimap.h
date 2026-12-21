// minimap.h - draws the minimap disc.
#pragma once

#include "game/game.h"
#include "game/markers.h"
#include "game/terrain.h"
#include "render/draw.h"
#include "render/terrain_draw.h"
#include "ui/config.h"
#include "ui/trail.h"

namespace sn2mm {

// Draws one frame of the minimap. Pure output: reads the snapshots it is handed
// and the config it is given, touches no game state, so it is safe to call from
// the render thread's detour.
//
// `markers` is the pair MarkerScanner::snapshot() returns. It may be an empty
// snapshot (count 0, markers null) before the first scan; the disc then draws
// without its marker layer.
//
// `cfg` is not const-by-habit: it carries the live zoom stop and visibility, so
// passing it in rather than reading a file-scope constant is what makes N and M
// take effect on the next frame.
// `terrain` is the most recent TerrainSampler snapshot; when it is not valid
// (or showTerrain is off) the disc is drawn without bathymetry.
// `trail` is the player's recent track, drawn between the terrain and the
// markers: it is a memory of where you were, so it belongs under everything you
// are being told to look at.
TerrainCoverage minimapDraw(Painter& painter, const PlayerState& player,
                            const MarkerSnapshot& markers, const TerrainSnapshot& terrain,
                            const TrailSnapshot& trail, const Config& cfg);

// Converts a client-pixel point into an offset from the player, in metres.
//
// The exact inverse of the transform that places the markers, so a click on a
// dot reports the dot's position and not a mirrored or rotated guess. Returns
// false when the point is outside the disc - the caller then knows the click was
// not aimed at the map at all, which is the difference between "pan the map" and
// "the player clicked the world".
//
// Lives here rather than in the click handler because the layout (centre and
// radius) is computed by the drawing code from the config, and a second copy of
// that arithmetic is exactly how a hit-test drifts out of sync with what is
// drawn.
bool minimapScreenToWorld(const Painter& painter, const Config& cfg, float screenX, float screenY,
                         double heading, double* outDx, double* outDy);

// The disc's geometry in client pixels, for code outside the drawing path.
//
// Exists so the input hook can be told where to swallow mouse events without
// duplicating layoutFor(): the circle the mod tells the hook about and the
// circle it draws have to be the same circle, or a player clicks a pixel the
// map calls its own and watches the camera turn anyway.
//
// Returns false when the map is not on screen at all (hidden), in which case
// nothing should be swallowed.
bool minimapDiscGeometry(const Painter& painter, const Config& cfg, float* outCx, float* outCy,
                         float* outRadius);

}  // namespace sn2mm
