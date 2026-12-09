#include "ui/minimap.h"

#include <cmath>
#include <cstdio>

#include "game/markers.h"
#include "ui/config.h"
#include "ui/geom.h"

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
    // The map plane is XY, so north is a direction in that plane. The engine
    // exposes no compass, so this was measured instead of assumed: walking a
    // straight 104.6 m line on compass 0 moved the player to -Y (within 0.3
    // degrees), and the same run on compass 90 moved them to +X. North is -Y.
    // That is now settled, so there is no config flag to get wrong.
    const double northX = 0.0;
    const double northY = -1.0;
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

    // Lines are stacked from the bottom of the disc down. Counting them as they
    // are drawn, rather than adding up the same conditionals again to place the
    // next one, is what keeps the gaps right when a line is turned off.
    int line = 0;
    const auto lineY = [&]() { return l.cy + l.radius + cfg.readoutGap + lineHeight * line; };
    const auto drawLine = [&](const char* text) {
        const float w = p.textWidth(text) * scale;
        p.textSizedBold(centredX(p, l, cfg, w), lineY(), cfg.colText, text, size);
        ++line;
    };

    if (cfg.showDepth) {
        std::snprintf(buffer, sizeof(buffer), "DEPTH %.0f m", player.depth);
        drawLine(buffer);
    }
    if (cfg.showHeading) {
        // The bearing is what a player acts on; the raw axes below are only
        // there to be checked against the game's own readout. Round to whole
        // degrees *before* formatting, so a 359.7 degree heading prints as 000
        // and not as "360" with a dropped sector name.
        const int bearing = compassBearingInt(player.heading);
        std::snprintf(buffer, sizeof(buffer), "HDG %03d %s", bearing,
                      compassPoint(static_cast<double>(bearing)));
        drawLine(buffer);
    }
    if (cfg.showCoordinates) {
        // Print all three engine axes rather than guessing which pair the game
        // shows on its own HUD, so the numbers can be checked against any
        // in-game readout without translating axis names in your head.
        std::snprintf(buffer, sizeof(buffer), "X %.0f  Y %.0f  Z %.0f", player.location.X / 100.0,
                      player.location.Y / 100.0, player.location.Z / 100.0);
        drawLine(buffer);
    }
}

void drawMarkers(Painter& p, const Layout& l, const MarkerSnapshot& snap, double heading,
                 const Config& cfg) {
    if (snap.markers == nullptr || snap.count <= 0) {
        return;
    }

    // Rotation uses this frame's heading, not the one captured at scan time.
    // The disc is heading-up: the player arrow and the north marker spin with
    // the live heading, so markers rotated by a heading up to half a second old
    // would lag the whole disc by as much as 45 degrees during a turn. The scan
    // origin is still used for the translation, because that is what keeps the
    // stored distanceMetres and the dot's position measured from the same point;
    // the resulting drift of a couple of metres is invisible on a 150 m disc.
    for (int i = 0; i < snap.count; ++i) {
        const Marker& m = snap.markers[i];
        if (m.kind == MarkerKind::Beacon && !cfg.showBeacons) {
            continue;
        }
        if (m.kind == MarkerKind::Vehicle && !cfg.showVehicles) {
            continue;
        }
        if (m.kind == MarkerKind::Base && !cfg.showBases) {
            continue;
        }

        const double dx = (m.location.X - snap.origin.X) / 100.0;
        const double dy = (m.location.Y - snap.origin.Y) / 100.0;
        const MarkerPlacement place = placeMarker(dx, dy, heading, l.radius,
                                                  static_cast<double>(kConfig.rangeMetres),
                                                  cfg.clampMarkersToRim);
        if (!markerVisible(place, cfg.clampMarkersToRim)) {
            continue;
        }

        const float x = l.cx + place.x;
        const float y = l.cy + place.y;

        // Dot radius falls off with distance between the two configured bounds.
        // Clamped because the stored distance can exceed the cull radius for a
        // clamped marker.
        float t = m.distanceMetres / kConfig.rangeMetres;
        if (t > 1.0f) {
            t = 1.0f;
        }
        const float radius =
            cfg.markerDotMax + (cfg.markerDotMin - cfg.markerDotMax) * t;

        uint32_t colour = cfg.colBeacon;
        if (m.kind == MarkerKind::Vehicle) {
            colour = cfg.colVehicle;
        } else if (m.kind == MarkerKind::Base) {
            colour = cfg.colBase;
        }

        if (place.onRim) {
            // Hollow ring on the rim: "in this direction, further than the disc
            // covers". A filled dot would claim a distance it does not have.
            p.circle(x, y, radius, colour, 1.5f);
        } else {
            p.circleFilled(x, y, radius, colour);
        }

        // Distance label only for things near enough that the number is
        // actionable, and never for a rim-clamped marker whose distance is
        // beyond the disc's own scale.
        const float base = p.baseTextSize();
        if (!place.onRim && m.distanceMetres <= cfg.markerLabelMetres && base > 1.0f) {
            // The base size is read from the draw list and is 0 before the first
            // NewFrame that knows the font. Guarding it here rather than at the
            // caller keeps the other marker drawing (which needs no text) alive.
            const float size = base * 1.1f;
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "%dm",
                          static_cast<int>(m.distanceMetres + 0.5f));
            const float w = p.textWidth(buffer) * (size / base);
            p.textSizedBold(x - w * 0.5f, y - radius - size - 1.0f, cfg.colMarkerText, buffer,
                            size);
        }
    }
}

}  // namespace

void minimapDraw(Painter& painter, const PlayerState& player, const MarkerSnapshot& markers) {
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

    // Markers go under the player arrow and the north marker: when three things
    // overlap at the centre, the one you are looking at is your own position.
    drawMarkers(painter, l, markers, player.heading, kConfig);

    drawNorthMarker(painter, l, player, kConfig);
    drawPlayerArrow(painter, l, kConfig);
    drawReadout(painter, l, player, kConfig);
}

}  // namespace sn2mm
