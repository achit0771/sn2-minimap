// minimap.h - draws the minimap disc.
#pragma once

#include "game/game.h"
#include "game/markers.h"
#include "game/terrain.h"
#include "render/draw.h"
#include "ui/config.h"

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
void minimapDraw(Painter& painter, const PlayerState& player, const MarkerSnapshot& markers,
                 const TerrainSnapshot& terrain, const Config& cfg);

}  // namespace sn2mm
