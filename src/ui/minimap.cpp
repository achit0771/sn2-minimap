#include "ui/minimap.h"

#include <cmath>
#include <cstdio>

#include "ui/config.h"

namespace sn2mm {

namespace {

constexpr double kPi = 3.14159265358979323846;

const Config kConfig;

// The disc is drawn bottom-left, which keeps it clear of the game's own HUD
// clusters (hotbar bottom-centre, status bottom-right, objective top-right).
struct Layout {
    float cx;
    float cy;
    float radius;
};

Layout layoutFor(const Painter& painter, const Config& cfg) {
    const float r = cfg.size * 0.5f;
    return Layout{r + cfg.margin, painter.height() - r - cfg.margin, r};
}

// World-space offset -> disc-space offset, rotated so the player always faces
// up. "Forward" is -Y on screen, which is what players expect from a minimap.
void worldToDisc(double dx, double dz, double heading, double scale, float* outX, float* outY) {
    // Rotate the world vector into player space.
    const double c = std::cos(-heading);
    const double s = std::sin(-heading);
    const double px = dx * c - dz * s;
    const double pz = dx * s + dz * c;
    // +X (world east when facing north) maps to screen +X; +Z maps to screen
    // -Y so that "ahead" points up.
    *outX = static_cast<float>(px * scale);
    *outY = static_cast<float>(-pz * scale);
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
    // North is world -Z in Subnautica's convention (Z grows towards the south),
    // so the marker slides around the rim as the player turns.
    const double northX = 0.0;
    const double northZ = -1.0;
    float ox = 0.0f;
    float oy = 0.0f;
    worldToDisc(northX, northZ, player.heading, l.radius, &ox, &oy);

    const float len = std::sqrt(ox * ox + oy * oy);
    if (len < 1e-3f) {
        return;
    }
    ox = ox / len * (l.radius - 2.0f);
    oy = oy / len * (l.radius - 2.0f);

    const float x = l.cx + ox;
    const float y = l.cy + oy;
    p.circleFilled(x, y, 3.5f, cfg.colNorth);
    p.text(x - 3.5f, y - 16.0f, cfg.colNorth, "N");
}

void drawReadout(Painter& p, const Layout& l, const PlayerState& player, const Config& cfg) {
    // The readout sits above the disc rather than below it: the disc is anchored
    // to the bottom edge, so anything drawn underneath lands off-screen on tall
    // aspect ratios.
    const float size = p.baseTextSize() + cfg.readoutSizeDelta;
    const float lineHeight = size + 4.0f;
    const float x = l.cx - l.radius;
    float y = l.cy - l.radius - 6.0f - lineHeight;

    char buffer[128];
    if (cfg.showDepth) {
        std::snprintf(buffer, sizeof(buffer), "DEPTH %.0f m", player.depth);
        p.textSized(x, y, cfg.colText, buffer, size);
        y -= lineHeight;
    }
    if (cfg.showCoordinates) {
        std::snprintf(buffer, sizeof(buffer), "X %.0f  Z %.0f", player.location.X / 100.0,
                      player.location.Z / 100.0);
        p.textSized(x, y, cfg.colText, buffer, size);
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
        painter.text(l.cx - 24.0f, l.cy - 4.0f, kConfig.colText, "no world");
        return;
    }

    drawNorthMarker(painter, l, player, kConfig);
    drawPlayerArrow(painter, l, kConfig);
    drawReadout(painter, l, player, kConfig);
}

}  // namespace sn2mm
