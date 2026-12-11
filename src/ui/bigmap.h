// bigmap.h - the fullscreen map.
//
// The disc answers "what is around me". This answers "where is it", and the two
// want different things: the disc rotates with the player and shows one zoom stop
// at a time, while a reference map has to be north-up, pan around, and cover the
// whole world at once. Sharing one code path would compromise both.
//
// The basemap is assets/sn2map.bin (render/mapasset.h); the points drawn on top
// come from the same file, so what is shown here is the wiki's own cartography
// rather than a guess sampled from the heightfield.
#pragma once

#include "game/game.h"
#include "render/draw.h"
#include "ui/config.h"
#include "ui/input.h"

namespace sn2mm {

// The map's own view state. Not part of Config: the config is the player's
// settings and is written back to the JSON file, this is where they left the map
// open, and persisting it would mean a player who panned somewhere odd finds the
// map there on the next launch.
struct BigMapState {
    bool open = false;
    // Centre of the view, in world centimetres.
    double centreX = 0.0;
    double centreY = 0.0;
    // Metres of world per screen pixel. Smaller is closer.
    double metresPerPixel = 1.0;
    // True while a drag that started on the map is still held. Panning is a drag,
    // and a click that never moved is a click - the two are the same button, so
    // the movement decides which one it was.
    bool dragging = false;
    float dragStartX = 0.0f;
    float dragStartY = 0.0f;
    double dragStartCentreX = 0.0;
    double dragStartCentreY = 0.0;
    // True while the view is following the player. Any pan clears it; pressing
    // the "centre" key sets it again.
    bool followPlayer = true;
    // The panel as drawn last frame, in client pixels. Kept here so the
    // click and pan paths can convert between spaces without being handed a
    // Painter - they run in the input code, which has no business knowing how to
    // draw. Zero until the first frame.
    float panelWidth = 0.0f;
    float panelHeight = 0.0f;
    int pressedCount = 0;
};

BigMapState& bigMap();

// Opens or closes the map. Called from the input path.
void bigMapToggle();

bool bigMapIsOpen();

// Input for this frame. Must run on the render thread, before bigMapDraw, and
// only while the map is open - the keys below are the map's own and must not
// steal bindings from the disc.
void bigMapTick(const PointerState& pointer, const PlayerState& player);

// Draws the map over the whole client area. Does nothing when closed.
void bigMapDraw(Painter& painter, const PlayerState& player, const Config& cfg);

// The on-screen rectangle the map occupies, in client pixels. Published to the
// input hook so a drag on the map does not also turn the camera - the same deal
// the disc gets, except that the map covers most of the screen and is therefore
// published as one big disc (a circle that contains every corner) rather than a
// rectangle, because that is the only shape the hook knows.
bool bigMapPanelRect(const Painter& painter, float* outX0, float* outY0, float* outX1,
                     float* outY1);

// Client pixels -> world centimetres, for both directions. The inverse is used by
// the click path and by the pan; keeping the pair together is what stops one of
// them drifting from the other.
void bigMapScreenToWorld(double screenX, double screenY, double* outX, double* outY);
void bigMapWorldToScreen(double xCm, double yCm, float* outX, float* outY);

}  // namespace sn2mm
