// config.h - tunables, kept in one place so behaviour can be adjusted without
// hunting through the drawing code.
#pragma once

#include <cstdint>

#include "render/basemap_size.h"

namespace sn2mm {

// Zoom stops, in metres from the centre to the rim. These are the values the
// player cycles with N; there is deliberately no free-form scaling, because a
// disc whose range you cannot name is one you cannot read a distance off.
//
// The widest stop is also the marker scanner's cull radius (see markers.cpp):
// a marker further out than the widest zoom would be invisible at every stop,
// so scanning past it is wasted work. Growing this table means growing that
// radius too.
inline constexpr float kZoomStopsMetres[] = {80.0f, 150.0f, 250.0f, 400.0f};
inline constexpr int kZoomStopCount = 4;

// Next stop index, wrapping at both ends. Lives here rather than in the input
// code because it is the one piece of the zoom with an off-by-one to get wrong,
// and here it can be unit tested without a window or a keyboard.
inline int cycleZoomStop(int current, int delta) {
    int stop = current + delta;
    // Wrap, not clamp: N is a cycle, and a player who overshoots the widest stop
    // expects to come back round to the tightest one rather than hit an
    // invisible wall. The modulo is written by hand because a negative dividend
    // would otherwise return a negative result in C++.
    stop %= kZoomStopCount;
    if (stop < 0) {
        stop += kZoomStopCount;
    }
    return stop;
}

// Colours in the JSON file are written the way a person thinks of a colour -
// "#RRGGBB" or "#RRGGBBAA", alpha last - and converted here into the
// 0xAABBGGRR that ImGui's packed formats expect. Keeping the two orders apart
// in the file is the whole point: a hex literal pasted straight into the source
// is where the blue/red swap bugs come from.
inline uint32_t nibbleOf(char c) {
    if (c >= '0' && c <= '9') return static_cast<uint32_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<uint32_t>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<uint32_t>(c - 'A' + 10);
    return 0xFFFFFFFFu;
}

inline bool parseColourHex(const char* text, uint32_t* out) {
    if (text == nullptr || out == nullptr) return false;
    if (text[0] == '#') ++text;
    char digits[8] = {0};
    int n = 0;
    for (; text[n] != '\0'; ++n) {
        if (n >= 8) return false;
        if (nibbleOf(text[n]) == 0xFFFFFFFFu) return false;
        digits[n] = text[n];
    }
    if (n != 6 && n != 8) return false;

    const uint32_t r = (nibbleOf(digits[0]) << 4) | nibbleOf(digits[1]);
    const uint32_t g = (nibbleOf(digits[2]) << 4) | nibbleOf(digits[3]);
    const uint32_t b = (nibbleOf(digits[4]) << 4) | nibbleOf(digits[5]);
    const uint32_t a = (n == 8) ? ((nibbleOf(digits[6]) << 4) | nibbleOf(digits[7])) : 0xFFu;
    *out = (a << 24) | (b << 16) | (g << 8) | r;
    return true;
}

// The inverse, for writing the template file. Bytes in, hex out, alpha last.
inline void formatColourHex(uint32_t colour, char* out, int capacity) {
    static const char kDigits[] = "0123456789ABCDEF";
    if (out == nullptr || capacity < 10) return;
    const uint32_t a = (colour >> 24) & 0xFFu;
    const uint32_t b = (colour >> 16) & 0xFFu;
    const uint32_t g = (colour >> 8) & 0xFFu;
    const uint32_t r = colour & 0xFFu;
    const uint32_t order[4] = {r, g, b, a};
    out[0] = '#';
    for (int i = 0; i < 4; ++i) {
        out[1 + i * 2] = kDigits[(order[i] >> 4) & 0xF];
        out[2 + i * 2] = kDigits[order[i] & 0xF];
    }
    out[9] = '\0';
}

struct Config {
    // --- layout ---------------------------------------------------------
    float size = 320.0f;      // diameter of the minimap disc, pixels
    float margin = 16.0f;     // distance from the screen edge
    // Top-right rather than top-left: the game's own HUD runs along the bottom
    // (hotbar bottom-centre, status bottom-right) and the objectives panel sits
    // top-left, so top-right is the corner nothing else wants.
    bool anchorRight = true;
    float opacity = 0.85f;    // background alpha, 0..1

    // M hides the whole overlay. Kept in the config rather than in the input
    // code so the drawing code has one place to ask "should I draw at all".
    bool visible = true;

    // --- DPI -------------------------------------------------------------
    // 0 means "follow the game window's DPI": every pixel size above is scaled
    // by dpi/96, so the overlay keeps the same physical size on a 4K laptop at
    // 200% as on a 1080p monitor at 100%. A positive value pins the scale by
    // hand (mouse hit areas follow the same factor, see resolveUiScale).
    float uiScale = 0.0f;

    // 仅用于小地图圆盘的独立倍率（不乘 DPI，也不影响全屏地图 / 性能面板）。
    // 0.3.4 的 320 px 觉得太小、0.4.0 的 320*1.5=480 px 觉得太大时的中间值：
    // 1.25 => 400 px。改这里等于改小地图整体尺寸与命中区域。
    float minimapScale = 1.25f;

    // Performance panel (F3). Startup value only - F3 toggles it at runtime,
    // like visible, so a settings reload does not bring it back or take it away.
    bool showPerf = false;

    // --- scale ----------------------------------------------------------
    // Index into kZoomStopsMetres. The rim of the disc is this many metres from
    // the centre; anything beyond it is clamped to the rim (or dropped, see
    // clampMarkersToRim).
    int zoomStop = 1;

    float rangeMetres() const { return kZoomStopsMetres[zoomStop]; }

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

    // --- terrain --------------------------------------------------------
    // The sea floor under the disc, shaded by depth. On by default:
    // a dark disc with no terrain reads as a rendering bug; the sampler is
    // game-thread only and cached.
    bool showTerrain = true;
    // Alpha of the terrain fill. The disc background is already 0xD0; a fully
    // opaque terrain would hide the grid and rings drawn under it, so the fill
    // is translucent enough to keep them legible.
    float terrainOpacity = 0.92f;
    // Depth bands, in metres. Adjacent screen blocks are merged into one
    // rectangle only when they land in the same band, so this is the knob that
    // trades contour detail against draw calls. 5 m reads as a chart; below
    // about 2 m the bands are finer than the heightfield itself.
    float terrainBandMetres = 5.0f;

    // Warn where a terrain surface sits above the player. The disc can only draw
    // the topmost surface (see render/ceiling.h for why that is a hard limit of
    // GetHeightAtLocation, not a shortcut), so an overhang hides the floor under
    // it and looks exactly like open water. Tinting those blocks is the one true
    // statement the map can still make about them.
    //
    // On by default: it is a warning, and a warning you have to discover in the
    // settings file has already failed. The threshold is deliberately small - the
    // 150 m probe found the highest nearby surface only 18.7 m above the player,
    // so anything above 10 m would almost never fire.
    bool showCeilingWarn = true;
    float ceilingWarnMetres = 5.0f;
    // How strongly the warning tint mixes into the depth colour. A full replace
    // would erase the bathymetry where it matters most; this reads as "different"
    // while the depth ramp stays legible underneath.
    //
    // Measured, not guessed: at 0.55 over the teal shelf the mix came out (164,170,104),
    // which is the same sort of brightness as the shelf and reads as a smudge; at 0.75
    // it is (196,167,78), clearly a separate layer, and the depth shading underneath is
    // still readable. 1.0 hides the depth ramp completely.
    float ceilingWarnTint = 0.75f;

    // --- markers --------------------------------------------------------
    // Per-layer toggles. Beacons and bases are what you navigate by; vehicles
    // matter less (you can usually see your own) but are cheap to keep on.
    bool showBeacons = true;
    bool showVehicles = true;
    bool showBases = true;
    // Off by default: in single player there is never anything to draw, and the
    // layer only becomes interesting once you are actually playing together.
    bool showTeammates = false;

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

    // --- big map ----------------------------------------------------------
    // Fixed on first open for this session. Supported sizes are 1024, 2048 and 4096.
    int bigMapTextureSize = kDefaultBasemapTexels;

    // The points from the wiki dump drawn over the basemap. On by default: they
    // are what makes the map a map rather than a picture, and they are the only
    // way to find a named place without a beacon on it.
    bool bigMapShowPoints = true;
    // Upper bound on the labels drawn in one frame. Beyond a few dozen the panel
    // is a wall of text and the browser (tools/run_bake) is the right tool; this
    // is a drawing budget, not a data limit.
    int bigMapMaxLabels = 40;

    // The player's own marks (ui/usermarks.h), drawn over the wiki points. On by
    // default: they are the only thing on this map the player put there, and a
    // map whose own pins can vanish without explanation is worse than no pins.
    bool bigMapShowUserMarks = true;

    // How close, in screen pixels, a click has to land to pick an existing mark
    // instead of dropping a new one. Sized to the mark's drawn radius plus a few
    // pixels of slop: too small and marks are impossible to hit at wide zoom, too
    // large and every click near one edits it instead of adding beside it.
    float bigMapMarkHitPx = 12.0f;

// The bearing-and-distance line on the status strip: which way to turn and
    // how far, to the selected mark, or to the nearest game marker when nothing
    // is selected. On by default because it is the only readout that answers
    // "where is the thing I am looking for" rather than "where am I".
    bool bigMapShowBearing = true;

    // Which save the marks belong to. Empty means "work it out": usermarks.cpp
    // picks the most recently written savegame_*.sav. Set it to pin the marks to
    // one save by hand, which is the only way out of a wrong guess - the file name
    // is the only save identity the game leaves on disk.
    //
    // A plain char array rather than std::string: Config is copied by value in the
    // reload path and written field by field in the template, and a std::string
    // would drag an allocation into both for no benefit at this length.
    static constexpr int kMarksSaveIdChars = 48;
    char marksSaveId[kMarksSaveIdChars] = {0};

    // --- trail -------------------------------------------------------------
    // The line showing where you have been. On by default: the first thing a
    // player does in a new cave is swim in a circle, and the second thing is
    // wish they could see the circle.
    bool showTrail = true;

    // How far back the trail remembers, in minutes. Five by default: long enough
    // to cover a dive and the swim back out, short enough that the line still
    // means "recently" rather than "ever".
    //
    // Zero turns the trail off. The unit test pins that, because "0" reading as
    // "keep everything" is the sort of inversion nobody reports as a bug.
    float trailMinutes = 5.0f;

    // Metres between recorded points. Sampling by distance rather than by frame
    // is what keeps a stationary player from filling the buffer: at 3 m a
    // 5-minute window holds any speed the game offers.
    float trailSampleMetres = 3.0f;

    // Which maps draw it. Both by default - the disc for "how do I get back
    // right now", the big map for the whole route.
    bool trailOnDisc = true;
    bool trailOnBigMap = true;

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
    // Overhead-terrain tint. Amber, because it is the one hue already used on the
    // disc for "something to notice" (colBeacon) and it survives being mixed into
    // both the pale shelf and the navy trench without turning either into mud.
    uint32_t colCeilingWarn = 0xFF30B0FF;
    // The trail is a memory of where you were, not a thing to find, so it is
    // dimmer than every marker tint and slightly warm: a cool line on a navy
    // disc reads as another piece of the map, a warm one as your own history.
    uint32_t colTrail = 0x90C08060;
    // Teammates are people, not things, so they get a hue no other marker uses:
    // a warm pink that is neither the amber of "find this", the green of "yours",
    // nor the white of "a structure".
    uint32_t colTeammate = 0xFF8070FF;
};

}  // namespace sn2mm
