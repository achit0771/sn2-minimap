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

    // Which direction on the map plane points north. UE gives us a coordinate
    // system but not a compass, so this is a one-time calibration: stand at a
    // landmark, see which rim the N lands on, flip if it is wrong. False means
    // north is +Y.
    bool northIsNegativeY = false;

    // --- text -----------------------------------------------------------
    // Pixels added to the game's own font size for the coordinate readout.
    // Expressed as a delta rather than an absolute size so it stays legible if
    // the player changes the game's UI scale.
    float readoutSizeDelta = 3.0f;

    // --- colours (0xAABBGGRR, as ImGui expects) --------------------------
    uint32_t colBackground = 0xD0100A08;
    uint32_t colBorder = 0xFFB0A090;
    uint32_t colGrid = 0x30FFFFFF;
    uint32_t colRing = 0x50FFFFFF;
    uint32_t colPlayer = 0xFF40E0FF;
    uint32_t colNorth = 0xFF5050FF;
    uint32_t colText = 0xFFE0E0E0;
};

}  // namespace sn2mm
