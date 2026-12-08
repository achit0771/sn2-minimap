#include "ui/minimap.h"

#include <cmath>
#include <cstdio>

#include "ui/config.h"

namespace sn2mm {

namespace {

constexpr double kPi = 3.14159265358979323846;

const Config kConfig;

// The disc is drawn top-left. The game's own HUD clusters live along the bottom
// (hotbar bottom-centre, status bottom-right) and top-right (objectives), so the
// top-left corner is the one region that stays clear of all of them.
struct Layout {
    float cx;
    float cy;
    float radius;
};

Layout layoutFor(const Painter& painter, const Config& cfg) {
    (void)painter;  // anchored to the corner, so the screen size no longer matters
    const float r = cfg.size * 0.5f;
    return Layout{r + cfg.margin, r + cfg.margin, r};
}

// World-space offset -> disc-space offset, rotated so the player always faces
// up. "Forward" is -Y on screen, which is what players expect from a minimap.
//
// The map plane is world XY, not XZ. UE keeps Z as the vertical axis, and the
// game's own telemetry confirms it: diving takes Z from 2.4 to -13.8 while the
// forward vector's Z component stays 0.00. Feeding Z into a horizontal axis
// makes the disc swing wildly as the player changes depth.
void worldToDisc(double dx, double dy, double heading, double scale, float* outX, float* outY) {
    // Rotate the world vector into player space.
    const double c = std::cos(-heading);
    const double s = std::sin(-heading);
    const double px = dx * c - dy * s;
    const double py = dx * s + dy * c;
    // +X (world east when facing north) maps to screen +X; +Y maps to screen
    // -Y so that "ahead" points up.
    *outX = static_cast<float>(px * scale);
    *outY = static_cast<float>(-py * scale);
}

void drawBackdrop(Painter& p, const Layout& l, const Config& cfg) {
    // Opaque-ish disc so the world behind it does not fight the icons.
    p.circleFilled(l.cx, l.cy, l.radius, cfg.colBackground);
    p.circle(l.cx, l.cy, l.radius, cfg.colBorder, 2.0f);
}

void drawRangeRings(Painter& p, const Layout& l, const Config& cfg) {
    if (!cfg.showRangeRings) {
        return;
    }
    // Two rings: one third and two thirds of the way out. Enough to judge
    // distance without turning the disc into a spider web.
    p.circle(l.cx, l.cy, l.radius * 0.3333f, cfg.colRing, 1.0f);
    p.circle(l.cx, l.cy, l.radius * 0.6667f, cfg.colRing, 1.0f);
}

void drawGrid(Painter& p, const Layout& l, const Config& cfg) {
    if (!cfg.showGrid) {
        return;
    }
    // Crosshair through the centre, clipped to the disc by drawing only the
    // segments inside the circle.
    const float half = l.radius * 0.7071f;  // radius / sqrt(2)
    p.line(l.cx - half, l.cy, l.cx + half, l.cy, cfg.colGrid, 1.0f);
    p.line(l.cx, l.cy - half, l.cx, l.cy + half, cfg.colGrid, 1.0f);
}

void drawPlayerArrow(Painter& p, const Layout& l, const Config& cfg) {
    // A small triangle at the centre pointing up: the player is always centred
    // and always faces up, so this doubles as the "which way is forward" cue.
    const float tip = 7.0f;
    const float back = 5.0f;
    const float halfWidth = 4.5f;
    p.triangleFilled(l.cx, l.cy - tip, l.cx - halfWidth, l.cy + back, l.cx + halfWidth, l.cy + back,
                     cfg.colPlayer);
}

void drawNorthMarker(Painter& p, const Layout& l, const PlayerState& player, const Config& cfg) {
    if (!cfg.showNorthMarker) {
        return;
    }
    // The map plane is XY, so north is a direction in that plane. Which sign of
    // Y is north is not something the engine tells us through the symbols we
    // use, so it comes from the config and is settled by walking to a known
    // landmark once. Flipping this value flips the marker to the other rim.
    const double northX = 0.0;
    const double northY = cfg.northIsNegativeY ? -1.0 : 1.0;
    float ox = 0.0f;
    float oy = 0.0f;
    worldToDisc(northX, northY, player.heading, l.radius, &ox, &oy);

    const float len = std::sqrt(ox * ox + oy * oy);
    if (len < 1e-3f) {
        return;
    }
    ox = ox / len * (l.radius - 2.0f);
    oy = oy / len * (l.radius - 2.0f);

    const float x = l.cx + ox;
    const float y = l.cy + oy;
    p.circleFilled(x, y, 3.5f, cfg.colNorth);
    // The letter scales with the disc rather than the font, so it stays legible
    // on a small disc and does not swamp a large one.
    const float letter = l.radius * 0.11f;
    p.textSizedBold(x - letter * 0.30f, y - letter * 1.5f, cfg.colNorth, "N", letter);
}

// Centre a line on the disc, but never let it run off the screen. The disc sits
// close enough to the left edge that the coordinate line - which is wider than
// twice the distance to that edge - would otherwise start at a negative x and
// lose its leading axis label.
float centredX(const Painter& p, const Layout& l, const Config& cfg, float width) {
    float x = l.cx - width * 0.5f;
    if (x < cfg.margin) {
        x = cfg.margin;
    }
    const float rightLimit = p.width() - cfg.margin - width;
    if (x > rightLimit) {
        x = rightLimit;
    }
    return x;
}

void drawReadout(Painter& p, const Layout& l, const PlayerState& player, const Config& cfg) {
    // The readout sits under the disc, centred on it. The disc is anchored to the
    // top-left corner now, so there is nothing below it to collide with.
    const float base = p.baseTextSize();
    float size = base > 0.0f ? base * cfg.readoutScale : 26.0f;
    if (size < cfg.readoutMinSize) {
        size = cfg.readoutMinSize;
    }
    if (size > cfg.readoutMaxSize) {
        size = cfg.readoutMaxSize;
    }
    const float lineHeight = size + 4.0f;
    const float scale = base > 0.0f ? size / base : 1.0f;

    char buffer[128];

    if (cfg.showDepth) {
        std::snprintf(buffer, sizeof(buffer), "DEPTH %.0f m", player.depth);
        const float w = p.textWidth(buffer) * scale;
        p.textSizedBold(centredX(p, l, cfg, w), l.cy + l.radius + cfg.readoutGap, cfg.colText,
                        buffer, size);
    }
    if (cfg.showCoordinates) {
        // Print all three engine axes rather than guessing which pair the game
        // shows on its own HUD, so the numbers can be checked against any
        // in-game readout without translating axis names in your head.
        std::snprintf(buffer, sizeof(buffer), "X %.0f  Y %.0f  Z %.0f", player.location.X / 100.0,
                      player.location.Y / 100.0, player.location.Z / 100.0);
        const float y = l.cy + l.radius + cfg.readoutGap +
                        (cfg.showDepth ? lineHeight : 0.0f);
        const float w = p.textWidth(buffer) * scale;
        p.textSizedBold(centredX(p, l, cfg, w), y, cfg.colText, buffer, size);
    }
}

}  // namespace

void minimapDraw(Painter& painter, const PlayerState& player) {
    if (!painter.ready()) {
        return;
    }
    const Layout l = layoutFor(painter, kConfig);

    drawBackdrop(painter, l, kConfig);
    drawRangeRings(painter, l, kConfig);
    drawGrid(painter, l, kConfig);

    if (!player.valid) {
        // Keep the frame visible but obviously inert, so a missing world is
        // diagnosable at a glance instead of looking like a broken mod.
        const float size = painter.baseTextSize() * 1.2f;
        const float w = painter.textWidth("no world") * (size / painter.baseTextSize());
        painter.textSized(l.cx - w * 0.5f, l.cy - size * 0.5f, kConfig.colText, "no world", size);
        return;
    }

    drawNorthMarker(painter, l, player, kConfig);
    drawPlayerArrow(painter, l, kConfig);
    drawReadout(painter, l, player, kConfig);
}

}  // namespace sn2mm
