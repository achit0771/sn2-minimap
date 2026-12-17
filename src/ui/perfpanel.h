// perfpanel.h - the on-demand performance overlay (F3).
//
// A small corner readout for "is the map what is costing frames, and how much
// headroom does the draw list have left". It shows three lines: this plugin's
// draw-callback time and frame cadence, the live draw-list counters (the same
// ones logged every 30 frames from plugin.cpp), and the UI scale in effect.
#pragma once

#include "render/draw.h"
#include "ui/config.h"

namespace sn2mm {

// Records the draw callback's time for this frame. Called once per frame.
void perfPanelSample(float frameMs);

// Draws the overlay in the bottom-left corner when cfg.showPerf is on.
// Called at the end of the draw callback, after the map has drawn.
void perfPanelDraw(Painter& painter, const Config& cfg);

}  // namespace sn2mm
