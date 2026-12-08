// minimap.h - draws the minimap disc.
#pragma once

#include "game/game.h"
#include "render/draw.h"

namespace sn2mm {

// Draws one frame of the minimap. Pure output: reads the snapshot, touches no
// game state, so it is safe to call from the render thread's detour.
void minimapDraw(Painter& painter, const PlayerState& player);

}  // namespace sn2mm
