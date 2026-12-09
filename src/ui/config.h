// config.h - tunables, kept in one place so behaviour can be adjusted without
// hunting through the drawing code.
#pragma once

#include <cstdint>

namespace sn2mm {

struct Config {
    // --- layout ---------------------------------------------------------
    float size = 220.0f;      // diameter of the minimap disc, pixels
    float margin = 16.0f;     // distance from the screen edge
    float opacity = 0.85f;    // background alpha, 0..1

    // --- scale ----------------------------------------------------------
    // World centimetres covered by the radius of the disc. 150 m means
    // anything further than 150 m is off the edge.
    float rangeMetres = 150.0f;

    // --- elements -------------------------------------------------------
    bool showGrid = true;
    bool showRangeRings = true;
    bool showNorthMarker = true;
    bool showCoordinates = true;
    bool showDepth = true;
    // Compass heading line. The three-axis coordinate row is debug information -
    // it tells you where you are but nothing a player can act on. A bearing is
    // the one number that answers "which way am I pointed", which is what you
    // actually need when the game's own HUD compass is off-screen or you are
    // swimming in the dark.
    bool showHeading = true;

    // --- markers --------------------------------------------------------
    // Per-layer toggles. Beacons and bases are what you navigate by; vehicles
    // matter less (you can usually see your own) but are cheap to keep on.
    bool showBeacons = true;
    bool showVehicles = true;
    bool showBases = true;

    // A marker's dot shrinks with distance so a far-off cluster does not read
    // as a blob of identical dots. These are the pixel radii at 0 m and at the
    // cull radius.
    float markerDotMin = 2.0f;
    float markerDotMax = 5.0f;
    // Markers closer than this show their distance as text. Further out the
    // number is noise on a 220 px disc - the dot's position already says it.
    float markerLabelMetres = 60.0f;

    // Markers outside the disc are clamped to the rim rather than dropped, so a
    // base 200 m away still shows which direction to swim. Set false to hide
    // them instead.
    bool clampMarkersToRim = true;

    // --- text -----------------------------------------------------------
    // Size of the coordinate readout as a multiple of the game's own font.
    // Relative rather than absolute pixels so it stays proportionate if the
    // player changes the UI scale. The result is clamped between the two
    // bounds below: at 4K the game's font is already large and a bare multiple
    // overshoots, at 1080p a bare multiple undershoots.
    float readoutScale = 2.0f;
    float readoutMinSize = 22.0f;  // pixels
    float readoutMaxSize = 46.0f;  // pixels

    // Gap between the bottom rim of the disc and the first line of the readout.
    float readoutGap = 6.0f;

    // --- colours (0xAABBGGRR, as ImGui expects) --------------------------
    uint32_t colBackground = 0xD0100A08;
    uint32_t colBorder = 0xFFB0A090;
    uint32_t colGrid = 0x30FFFFFF;
    uint32_t colRing = 0x50FFFFFF;
    uint32_t colPlayer = 0xFF40E0FF;
    uint32_t colNorth = 0xFF5050FF;
    uint32_t colText = 0xFFE0E0E0;
    // Marker tints, picked to stay apart on the dark blue disc: amber reads as
    // "something to find", green as "yours", white as "a structure".
    uint32_t colBeacon = 0xFF30C0F0;
    uint32_t colVehicle = 0xFF60E070;
    uint32_t colBase = 0xFFF0F0F0;
    // Marker distance labels are dimmer than the main readout so they do not
    // compete with it.
    uint32_t colMarkerText = 0xC0E0E0E0;
};

}  // namespace sn2mm
