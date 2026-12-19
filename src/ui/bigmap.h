// bigmap.h - the fullscreen map.
//
// The disc answers "what is around me". This answers "where is it", and the two
// want different things: the disc rotates with the player and shows one zoom stop
// at a time, while a reference map has to stay fixed (south-up, matching the wiki
// as displayed), pan around, and cover the whole world at once. Sharing one code path would compromise both.
//
// The basemap is assets/sn2map.bin (render/mapasset.h); the points drawn on top
// come from the same file, so what is shown here is the wiki's own cartography
// rather than a guess sampled from the heightfield.
#pragma once

#include "game/game.h"
#include "game/markers.h"
#include "render/draw.h"
#include "ui/config.h"
#include "ui/input.h"
#include "ui/trail.h"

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
    // Where the button went down, in client pixels. A press is a pan until it
    // moves; this is what makes "the press did not move, so it was a click" a
    // measurement rather than a guess. Written by bigMapTick, read by the click
    // path afterwards, because bigMapTick has already cleared `dragging` by the
    // time the release is seen.
    float pressX = 0.0f;
    float pressY = 0.0f;
    // Set by bigMapTick on the frame a press is released without having moved,
    // and cleared by the click path. It lives in the state rather than being
    // returned because bigMapTick has no return value and adding one would make
    // every caller that ignores it a silent bug.
    bool clickPending = false;
    float clickX = 0.0f;
    float clickY = 0.0f;
    // The selected mark, as an index into UserMarkStore, or -1. Held here rather
    // than in the store: a selection is a view state, it does not belong in a
    // file, and it has to survive the store reloading when the save changes.
    int selected = -1;
    // The panel as drawn last frame, in client pixels. Kept here so the
    // click and pan paths can convert between spaces without being handed a
    // Painter - they run in the input code, which has no business knowing how to
    // draw. Zero until the first frame.
    float panelWidth = 0.0f;
    float panelHeight = 0.0f;
    int pressedCount = 0;
    // The "manage marks" list panel (L). Scroll is in rows, not pixels, because
    // rows have a fixed height and the list is the only thing that scrolls.
    bool markListOpen = false;
    int markListScroll = 0;
    // GetTickCount64() deadline of the "click again to clear everything" state.
    // Zero means the button is in its normal, first-click state.
    unsigned long long markListClearUntil = 0;
    // True while the current press started inside the mark-list column. The
    // release then goes to the list (select/delete/clear) and never to the map,
    // so a click on a row cannot also drop a mark underneath the column.
    bool clickListOwned = false;
    bool clickFromList = false;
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
//
// Takes the marker snapshot because the bearing line on the map reports the
// nearest beacon/vehicle/base when nothing of the player's own is selected; the
// snapshot is the game thread's answer from this frame, so the strip and the
// disc never disagree about where a beacon is.
void bigMapDraw(Painter& painter, const PlayerState& player, const MarkerSnapshot& markers,
                const TrailSnapshot& trail, const Config& cfg);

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

// Where the view is centred right now, in world centimetres. The click path needs
// it to convert a screen point: it must not call bigMapScreenToWorld before the
// frame that resolves a following centre, or a click lands where the player was
// last frame.
void bigMapCentre(double* outX, double* outY);

// Runs the click that bigMapTick decided was a click, if there was one. This is
// the call the render path makes after bigMapTick and before bigMapDraw, so the
// frame that shows the new mark is the frame that created it.
bool bigMapConsumeClick(Painter& painter, const PlayerState& player);

// Handles a left click that landed on the panel and did not turn into a pan.
// Picks the mark under the cursor when there is one within the configured hit
// radius, and otherwise drops a new mark there. Returns the index that ended up
// selected, or -1.
//
// Takes the same Painter the frame was drawn with, because the hit radius is in
// screen pixels and the conversion needs the panel.
int bigMapClick(Painter& painter, const PlayerState& player, float screenX, float screenY);

// The marks' own keys while a mark is selected:
//
//   R  next label      F  next colour      Delete  remove it      Esc  deselect
//
// Called from the input path once per frame while the map is open, after
// bigMapTick. Returns true when it consumed a key, which is how the caller knows
// not to act on it as well.
bool bigMapMarkKeys();

}  // namespace sn2mm
