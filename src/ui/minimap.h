// minimap.h - draws the minimap disc.
#pragma once

#include "game/game.h"
#include "game/markers.h"
#include "render/draw.h"

namespace sn2mm {

// Draws one frame of the minimap. Pure output: reads the snapshots it is handed,
// touches no game state, so it is safe to call from the render thread's detour.
//
// `markers` is the pair MarkerScanner::snapshot() returns. It may be an empty
// snapshot (count 0, markers null) before the first scan; the disc then draws
// without its marker layer.
void minimapDraw(Painter& painter, const PlayerState& player, const MarkerSnapshot& markers);

}  // namespace sn2mm
