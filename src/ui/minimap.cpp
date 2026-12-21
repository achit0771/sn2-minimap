#include "ui/minimap.h"

#include <cmath>
#include <cstdio>

#include "game/markers.h"
#include "render/terrain_draw.h"
#include "ui/config.h"
#include "ui/gamewindow.h"
#include "ui/geom.h"

namespace sn2mm {

namespace {

// Where the disc sits and how big it is, in client pixels.
struct Layout {
    float cx;
    float cy;
    float radius;
    // DPI factor every pixel constant in this file is multiplied by, so the
    // drawing and the mouse hit tests read the same layoutFor() and can never
    // disagree about where the disc is.
    float scale;
};

// Upper bound on the readout's line count (depth, heading, coordinates). Used to
// size the staging arrays in drawReadout without a heap allocation per frame.
constexpr int kMaxReadoutLines = 4;

// The disc is anchored to a screen corner. A corner anchor rather than a
// fraction of the screen: the disc is sized in pixels, so a 1440p display gets
// the same disc as a 1080p one, and a HUD element belongs in a corner.
Layout layoutFor(const Painter& painter, const Config& cfg) {
    // Every pixel measure in this file is multiplied by one factor, computed in
    // one place. The same function answers the draw path and the mouse hit test
    // (minimapScreenToWorld / minimapDiscGeometry), so a DPI change cannot move
    // the drawn disc away from the region that swallows clicks.
    // 小地图尺寸只受 cfg.minimapScale 控制，不再跟随 DPI。
    // 0.4.0 的 uiScale 会把 320 px 放大到 480 px（144 DPI 下 1.5 倍）；
    // 0.3.4 的 320 px 又偏小，所以用可调的 minimapScale（默认 1.25 => 400 px）。
    // 全屏地图（bigmap.cpp）与性能面板（perfpanel.cpp）仍各自用 resolveUiScale，
    // 不受这里的改动影响。
    const float s = cfg.minimapScale;
    const float r = cfg.size * 0.5f * s;
    const float margin = cfg.margin * s;
    const float y = r + margin;
    // Anchored to a corner rather than to a fraction of the screen: the disc is
    // sized in pixels, so a 1440p display gets the same disc as a 1080p one and
    // the corner is where a HUD element belongs.
    //
    // The right corner is the one the player can spare. The game's own HUD runs
    // along the bottom (hotbar bottom-centre, status bottom-right) and the
    // objectives panel lives top-left, so top-right is the clear region.
    if (!cfg.anchorRight) {
        return Layout{r + margin, y, r, s};
    }
    // Without a client size yet (first frame) fall back to the left corner for
    // one frame rather than drawing off-screen at a negative x.
    const float width = painter.width();
    if (width < cfg.size * s + margin * 2.0f) {
        return Layout{r + margin, y, r, s};
    }
    return Layout{width - r - margin, y, r, s};
}

void drawBackdrop(Painter& p, const Layout& l, const Config& cfg) {
    // Opaque-ish disc so the world behind it does not fight the icons.
    //
    // The alpha comes from Config::opacity rather than from the colour's own
    // top byte: opacity is the knob a player would reach for, and a colour with
    // a baked-in alpha sitting next to an unused opacity field is how "the
    // slider does nothing" bugs start. The colour supplies the hue only.
    int alpha = static_cast<int>(cfg.opacity * 255.0f + 0.5f);
    if (alpha < 0) {
        alpha = 0;
    }
    if (alpha > 255) {
        alpha = 255;
    }
    const ImU32 background = (cfg.colBackground & 0x00FFFFFFu) |
                             (static_cast<ImU32>(alpha) << 24);

    p.circleFilled(l.cx, l.cy, l.radius, background);
    p.circle(l.cx, l.cy, l.radius, cfg.colBorder, 2.0f * l.scale);
}

void drawRangeRings(Painter& p, const Layout& l, const Config& cfg) {
    if (!cfg.showRangeRings) {
        return;
    }
    // Two rings: one third and two thirds of the way out. Enough to judge
    // distance without turning the disc into a spider web.
    p.circle(l.cx, l.cy, l.radius * 0.3333f, cfg.colRing, 1.0f * l.scale);
    p.circle(l.cx, l.cy, l.radius * 0.6667f, cfg.colRing, 1.0f * l.scale);
}

void drawGrid(Painter& p, const Layout& l, const Config& cfg) {
    if (!cfg.showGrid) {
        return;
    }
    // Crosshair through the centre, clipped to the disc by drawing only the
    // segments inside the circle.
    const float half = l.radius * 0.7071f;  // radius / sqrt(2)
    p.line(l.cx - half, l.cy, l.cx + half, l.cy, cfg.colGrid, 1.0f * l.scale);
    p.line(l.cx, l.cy - half, l.cx, l.cy + half, cfg.colGrid, 1.0f * l.scale);
}

// The radius, as a number, tucked against the bottom of the disc.
//
// Without it the zoom is invisible: the rings, the player arrow and the north
// marker all scale together, so a disc covering 80 m and one covering 400 m look
// identical apart from the markers on them. Printing the range is the cheapest
// way to make N legible, and it costs one short string on a dark patch of the
// disc where nothing else is drawn.
void drawScaleLabel(Painter& p, const Layout& l, const Config& cfg) {
    const float base = p.baseTextSize();
    if (base < 1.0f) {
        return;  // no font yet
    }
    const float size = base * 1.15f * l.scale;
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%.0f 米", static_cast<double>(cfg.rangeMetres()));
    const float w = p.textCjkWidth(buffer, size);
    // Just inside the rim, a little above the bottom edge - far enough in not to
    // collide with the border, far enough down not to sit on the crosshair.
    // colRing is far too faint for text (it is 31% alpha, meant to sit under
    // everything); the marker label colour is dim enough to stay secondary but
    // still readable over the backdrop.
    p.textCjk(l.cx - w * 0.5f, l.cy + l.radius * 0.74f, cfg.colMarkerText, buffer, size);
}

void drawPlayerArrow(Painter& p, const Layout& l, const Config& cfg) {
    // A small triangle at the centre pointing up: the player is always centred
    // and always faces up, so this doubles as the "which way is forward" cue.
    const float tip = 7.0f * l.scale;
    const float back = 5.0f * l.scale;
    const float halfWidth = 4.5f * l.scale;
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
    ox = ox / len * (l.radius - 2.0f * l.scale);
    oy = oy / len * (l.radius - 2.0f * l.scale);

    const float x = l.cx + ox;
    const float y = l.cy + oy;
    p.circleFilled(x, y, 3.5f * l.scale, cfg.colNorth);
    // The letter scales with the disc rather than the font, so it stays legible
    // on a small disc and does not swamp a large one.
    const float letter = l.radius * 0.11f;
    p.textSizedBold(x - letter * 0.30f, y - letter * 1.5f, cfg.colNorth, "N", letter);
}

// Centre axis shared by every readout line.
//
// The lines are centred as one block, not one at a time. The coordinate triple
// is wider than the disc, so centring each line on the disc's own axis leaves
// the long line pushed against the screen edge while the short ones sit on the
// axis - a ragged stack. One axis for the whole block keeps them nested.
//
// The block is centred on the disc first, then slid left when that would run it
// off the screen. The slide is not hypothetical: a coordinate triple at this
// size is wider than the room between the left margin and the disc's axis, so
// on a narrow window the axis ends up left of the disc's own. Deriving the axis
// from the widest line, rather than assuming it is the disc's, is what keeps the
// block on screen instead of clipped.
float readoutCentreX(const Painter& p, const Config& cfg, const Layout& l, float widest) {
    float x = l.cx;
    const float margin = cfg.margin * l.scale;
    const float leftLimit = margin + widest * 0.5f;
    const float rightLimit = p.width() - margin - widest * 0.5f;
    if (x > rightLimit) {
        x = rightLimit;
    }
    if (x < leftLimit) {
        x = leftLimit;
    }
    return x;
}

void drawReadout(Painter& p, const Layout& l, const PlayerState& player, const Config& cfg) {
    // The readout sits under the disc, centred on it. The disc is anchored to a
    // top corner, so there is nothing below it to collide with.
    const float base = p.baseTextSize();
    float size = base > 0.0f ? base * cfg.readoutScale : 26.0f;
    if (size < cfg.readoutMinSize) {
        size = cfg.readoutMinSize;
    }
    if (size > cfg.readoutMaxSize) {
        size = cfg.readoutMaxSize;
    }
    // The clamps above are configured in pixels at 100% DPI; the factor turns
    // them into pixels at the window's DPI.
    size *= l.scale;
    const float lineHeight = size + 4.0f * l.scale;

    // Build the lines first, then draw them: the block's left edge depends on
    // the widest line, which is only known once every enabled line exists.
    // Each line owns its storage - a single shared buffer would leave every
    // array slot pointing at the same text.
    char storage[kMaxReadoutLines][128];
    const char* lines[kMaxReadoutLines];
    float widths[kMaxReadoutLines];
    int count = 0;

    if (cfg.showDepth) {
        std::snprintf(storage[count], sizeof(storage[count]), "深度 %.0f 米", player.depth);
        lines[count] = storage[count];
        widths[count] = p.textCjkWidth(storage[count], size);
        ++count;
    }
    if (cfg.showHeading) {
        // The bearing is what a player acts on; the raw axes below are only
        // there to be checked against the game's own readout. Round to whole
        // degrees *before* formatting, so a 359.7 degree heading prints as 000
        // and not as "360" with a dropped sector name.
        const int bearing = compassBearingInt(player.heading);
        std::snprintf(storage[count], sizeof(storage[count]), "航向 %03d %s", bearing,
                      compassPoint(static_cast<double>(bearing)));
        lines[count] = storage[count];
        widths[count] = p.textCjkWidth(storage[count], size);
        ++count;
    }
    if (cfg.showCoordinates) {
        // Print all three engine axes rather than guessing which pair the game
        // shows on its own HUD, so the numbers can be checked against any
        // in-game readout without translating axis names in your head.
        std::snprintf(storage[count], sizeof(storage[count]), "X %.0f  Y %.0f  Z %.0f",
                      player.location.X / 100.0, player.location.Y / 100.0,
                      player.location.Z / 100.0);
        lines[count] = storage[count];
        widths[count] = p.textCjkWidth(storage[count], size);
        ++count;
    }

    float widest = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (widths[i] > widest) {
            widest = widths[i];
        }
    }
    const float centreX = readoutCentreX(p, cfg, l, widest);

    for (int i = 0; i < count; ++i) {
        // Centred on the block's axis: see readoutCentreX. The widest line sits
        // on it exactly; the shorter ones are symmetric about it.
        const float x = centreX - widths[i] * 0.5f;
        p.textCjk(x, l.cy + l.radius + cfg.readoutGap * l.scale + lineHeight * i, cfg.colText, lines[i],
                  size);
    }
}

// Rim markers are collapsed into this many angular buckets. The buckets have to
// stay far enough apart to read as separate directions, which is the whole point
// of a rim marker, so the count follows the disc's circumference rather than
// being a constant: at the default 320 px disc that is ~1005 px of rim, and 24
// buckets put the rings ~42 px apart. It also matches the compass's own 16-point
// resolution closely enough that a ring never claims more precision than the
// bearing label next to it.
constexpr int kRimBuckets = 24;

// One survivor per bucket: the nearest marker pointing that way.
struct RimSlot {
    int markerIndex = -1;
    double metres = 0.0;
};

// A distance label waiting to be drawn. Collected during the first pass instead
// of drawn inline so they can be laid out nearest-first: with a cluster of
// markers around the player the labels otherwise stack into an unreadable pile
// of "2m" over "5m" over "23m".
struct LabelSlot {
    float x = 0.0f;
    float y = 0.0f;
    float radius = 0.0f;
    float size = 0.0f;
    float halfWidth = 0.0f;
    float metres = 0.0f;
    uint32_t colour = 0;
    char text[16] = {};
};

// Beyond this many labels the disc is a wall of text anyway; the near ones have
// already claimed the space.
constexpr int kMaxLabels = 24;

// The player's recent track, under the markers.
//
// Drawn as segments rather than as one polyline: every segment is clipped to the
// disc on its own, and a polyline would need the same clipping to produce a
// second array of points anyway - with the added trap that a segment leaving and
// re-entering the disc would be joined across the gap by a straight line that
// never happened.
//
// The whole thing is skipped when nothing moved, which is the common case while
// a player is reading the map: the snapshot is a copy of 2048 points and walking
// it every frame to draw nothing would be the mod's most expensive no-op.
void drawTrail(Painter& p, const Layout& l, const PlayerState& player, const TrailSnapshot& trail,
               const Config& cfg) {
    if (!cfg.showTrail || !cfg.trailOnDisc || trail.count < 2 || !player.valid) {
        return;
    }
    const double rangeMetres = static_cast<double>(cfg.rangeMetres());
    const double pxPerMetre = rangeMetres > 0.0 ? l.radius / rangeMetres : 0.0;
    if (pxPerMetre <= 0.0) {
        return;
    }

    const double heading = player.heading;
    const double originX = player.location.X;
    const double originY = player.location.Y;

    // Project once per point, then walk the segments. Projecting inside the loop
    // would redo the rotation for every shared endpoint, and the endpoints are
    // shared by construction.
    ImVec2 previous;
    bool havePrevious = false;
    for (int i = 0; i < trail.count; ++i) {
        const TrailPoint& pt = trail.points[i];
        const double dxMetres = (pt.xCm - originX) / 100.0;
        const double dyMetres = (pt.yCm - originY) / 100.0;
        float ux = 0.0f;
        float uy = 0.0f;
        worldToDisc(dxMetres, dyMetres, heading, pxPerMetre, &ux, &uy);
        const ImVec2 current = ImVec2(ux, uy);
        if (!havePrevious) {
            previous = current;
            havePrevious = true;
            continue;
        }

        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = 0.0f;
        float y1 = 0.0f;
        if (clipSegmentToDisc(static_cast<double>(previous.x), static_cast<double>(previous.y),
                              static_cast<double>(current.x), static_cast<double>(current.y),
                              static_cast<double>(l.radius), &x0, &y0, &x1, &y1)) {
            p.line(l.cx + x0, l.cy + y0, l.cx + x1, l.cy + y1, cfg.colTrail, 2.0f * l.scale);
        }
        previous = current;
    }

    // The newest point gets a dot: the line says "this is where you came from",
    // and the dot says "this is the last place the trail saw you", which is
    // different information when the player has swum off the end of it.
    const TrailPoint& last = trail.points[trail.count - 1];
    float lx = 0.0f;
    float ly = 0.0f;
    worldToDisc((last.xCm - originX) / 100.0, (last.yCm - originY) / 100.0, heading, pxPerMetre, &lx,
                &ly);
    if (insideDisc(static_cast<double>(lx), static_cast<double>(ly),
                   static_cast<double>(l.radius))) {
        p.circleFilled(l.cx + lx, l.cy + ly, 2.5f * l.scale, cfg.colTrail);
    }
}

void drawMarkers(Painter& p, const Layout& l, const MarkerSnapshot& snap, double heading,
                 const Config& cfg) {
    if (snap.markers == nullptr || snap.count <= 0) {
        return;
    }

    // The disc's own scale, not a constant: the zoom stop in force this frame
    // decides how many metres the radius covers, and both the clamping and the
    // dot-size falloff have to agree with what the rings were drawn at.
    const double rangeMetres = static_cast<double>(cfg.rangeMetres());

    // Dot radius falls off with distance between the two configured bounds.
    // Clamped because the stored distance can exceed the cull radius for a
    // clamped marker.
    const auto radiusFor = [&](const Marker& m) {
        float t = m.distanceMetres / static_cast<float>(rangeMetres);
        if (t > 1.0f) {
            t = 1.0f;
        }
        return (cfg.markerDotMax + (cfg.markerDotMin - cfg.markerDotMax) * t) * l.scale;
    };

    const auto colourFor = [&](const Marker& m) {
        if (m.kind == MarkerKind::Vehicle) {
            return cfg.colVehicle;
        }
        if (m.kind == MarkerKind::Base) {
            return cfg.colBase;
        }
        if (m.kind == MarkerKind::Teammate) {
            return cfg.colTeammate;
        }
        return cfg.colBeacon;
    };

    // Rotation uses this frame's heading, not the one captured at scan time.
    // The disc is heading-up: the player arrow and the north marker spin with
    // the live heading, so markers rotated by a heading up to half a second old
    // would lag the whole disc by as much as 45 degrees during a turn. The scan
    // origin is still used for the translation, because that is what keeps the
    // stored distanceMetres and the dot's position measured from the same point;
    // the resulting drift of a couple of metres is invisible on a 150 m disc.

    RimSlot rim[kRimBuckets];
    LabelSlot labels[kMaxLabels];
    int labelCount = 0;

    // Pass 1 draws everything that lands inside the disc, and for everything that
    // does not, remembers only the nearest one per angular bucket. Nothing is
    // drawn for the rim here: the bucket's survivor is not known until every
    // marker has been seen, and drawing as we go would leave the losers on
    // screen.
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
        if (m.kind == MarkerKind::Teammate && !cfg.showTeammates) {
            continue;
        }

        const double dx = (m.location.X - snap.origin.X) / 100.0;
        const double dy = (m.location.Y - snap.origin.Y) / 100.0;
        const MarkerPlacement place = placeMarker(dx, dy, heading, l.radius, rangeMetres,
                                                  cfg.clampMarkersToRim);
        if (!markerVisible(place, cfg.clampMarkersToRim)) {
            continue;
        }

        if (place.onRim) {
            // The clamped point sits on the rim, so its screen angle *is* its
            // bearing. Bucketing on the angle rather than on the world bearing
            // keeps the buckets aligned with the picture as the disc rotates.
            double angle = std::atan2(static_cast<double>(place.y),
                                      static_cast<double>(place.x));
            if (angle < 0.0) {
                angle += 6.283185307179586;
            }
            int bucket = static_cast<int>(angle / 6.283185307179586 * kRimBuckets);
            if (bucket >= kRimBuckets) {
                bucket = kRimBuckets - 1;  // atan2 rounding at the wrap point
            }
            if (rim[bucket].markerIndex < 0 || m.distanceMetres < rim[bucket].metres) {
                rim[bucket].markerIndex = i;
                rim[bucket].metres = m.distanceMetres;
            }
            continue;
        }

        const float x = l.cx + place.x;
        const float y = l.cy + place.y;
        const float radius = radiusFor(m);
        p.circleFilled(x, y, radius, colourFor(m));

        // Distance label only for things near enough that the number is
        // actionable. A rim-clamped marker is never labelled: its distance is by
        // definition beyond the disc's own scale. Collecting rather than drawing
        // here lets the layout pass below resolve collisions between labels.
        const float base = p.baseTextSize();
        if (m.distanceMetres <= cfg.markerLabelMetres && base > 1.0f && labelCount < kMaxLabels) {
            // The base size is read from the draw list and is 0 before the first
            // NewFrame that knows the font. Guarding it here rather than at the
            // caller keeps the other marker drawing (which needs no text) alive.
            const float size = base * 1.1f * l.scale;
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "%dm",
                          static_cast<int>(m.distanceMetres + 0.5f));
            const float w = p.textCjkWidth(buffer, size);

            LabelSlot& slot = labels[labelCount++];
            slot.x = x;
            slot.y = y - radius - size - 1.0f * l.scale;
            slot.radius = radius;
            slot.size = size;
            slot.halfWidth = w * 0.5f;
            slot.metres = m.distanceMetres;
            slot.colour = cfg.colMarkerText;
            std::snprintf(slot.text, sizeof(slot.text), "%d米",
                          static_cast<int>(m.distanceMetres + 0.5f));
        }
    }

    // Labels are laid out nearest-first, because when several markers crowd the
    // same spot - a tadpole with its chassis and a couple of loose pieces, say -
    // the nearest one is the number the player is actually reading. Insertion
    // sort: at most kMaxLabels entries.
    for (int i = 1; i < labelCount; ++i) {
        const LabelSlot key = labels[i];
        int j = i - 1;
        while (j >= 0 && labels[j].metres > key.metres) {
            labels[j + 1] = labels[j];
            --j;
        }
        labels[j + 1] = key;
    }

    // Each label is nudged upwards while its box still collides with one already
    // placed. Stacking keeps every number legible; drawing them where they fall
    // produced "2m/5m/23m" printed on top of each other at the disc's centre.
    constexpr int kMaxNudges = 6;

    // Glyph boxes that merely touch still read as one string - "15m" ending at
    // x=2382 and "11m" starting at x=2385 printed as "15m11m", which is not a
    // number at all. Every box therefore carries a gap on each side, so two
    // labels side by side are treated as colliding and one of them moves.
    const float labelGapPx = 5.0f * l.scale;
    float placedTop[kMaxLabels];
    float placedBottom[kMaxLabels];
    float placedLeft[kMaxLabels];
    float placedRight[kMaxLabels];
    float placedAnchorX[kMaxLabels];
    float placedAnchorY[kMaxLabels];
    int placedCount = 0;

    // Markers closer together than this many pixels are the same cluster - a
    // tadpole sitting on its own chassis, a base's modules, two beacons dropped
    // on one outcrop. Labelling each one produced a ladder of "16m / 15m / 15m /
    // 13m" above the disc's centre, which reads as noise and buries the value
    // that matters. One label per cluster: the nearest, since the list is
    // already sorted nearest-first.
    const float clusterPixels = 14.0f * l.scale;

    for (int i = 0; i < labelCount; ++i) {
        LabelSlot& slot = labels[i];

        bool duplicated = false;
        for (int q = 0; q < placedCount; ++q) {
            const float ddx = slot.x - placedAnchorX[q];
            const float ddy = slot.y - placedAnchorY[q];
            if (ddx * ddx + ddy * ddy < clusterPixels * clusterPixels) {
                duplicated = true;
                break;
            }
        }
        if (duplicated) {
            continue;
        }

        float top = slot.y;
        int nudges = 0;
        bool collides = true;
        while (collides && nudges <= kMaxNudges) {
            collides = false;
            for (int q = 0; q < placedCount; ++q) {
                // Vertical overlap plus horizontal overlap means the two boxes
                // would print over each other. Both tests are inflated by the
                // gap, so labels that would touch are also pushed apart.
                const bool vOverlap = top < placedBottom[q] + labelGapPx &&
                                      top + slot.size > placedTop[q] - labelGapPx;
                const bool hOverlap = slot.x - slot.halfWidth < placedRight[q] + labelGapPx &&
                                      slot.x + slot.halfWidth > placedLeft[q] - labelGapPx;
                if (vOverlap && hOverlap) {
                    collides = true;
                    break;
                }
            }
            if (collides) {
                top -= slot.size + 2.0f * l.scale;
                ++nudges;
            }
        }
        if (collides) {
            continue;  // no room left: a missing label beats one printed over another
        }

        p.textCjk(slot.x - slot.halfWidth, top, slot.colour, slot.text, slot.size);

        placedTop[placedCount] = top;
        placedBottom[placedCount] = top + slot.size;
        placedLeft[placedCount] = slot.x - slot.halfWidth;
        placedRight[placedCount] = slot.x + slot.halfWidth;
        // The anchor, not the nudged box: clustering asks "is this the same
        // marker as one already labelled", which is about where the marker is,
        // not about where its text ended up after being moved out of the way.
        placedAnchorX[placedCount] = slot.x;
        placedAnchorY[placedCount] = slot.y;
        ++placedCount;
    }

    // Pass 2: the survivors, all hollow. A hollow ring says "in this direction,
    // further than the disc covers" - a filled dot would claim a distance it
    // does not have.
    for (int b = 0; b < kRimBuckets; ++b) {
        const int i = rim[b].markerIndex;
        if (i < 0) {
            continue;
        }
        const Marker& m = snap.markers[i];
        // Re-placed rather than remembered: one sqrt is cheaper than carrying a
        // parallel array of placements, and the inputs have not changed.
        const double dx = (m.location.X - snap.origin.X) / 100.0;
        const double dy = (m.location.Y - snap.origin.Y) / 100.0;
        const MarkerPlacement place = placeMarker(dx, dy, heading, l.radius, rangeMetres, true);
        p.circle(l.cx + place.x, l.cy + place.y, radiusFor(m), colourFor(m), 1.5f * l.scale);
    }
}

}  // namespace

TerrainCoverage minimapDraw(Painter& painter, const PlayerState& player,
                            const MarkerSnapshot& markers, const TerrainSnapshot& terrain,
                            const TrailSnapshot& trail, const Config& cfg) {
    if (!painter.ready() || !cfg.visible || !player.valid) {
        // 主界面 / 未进世界时 player.valid 为 false：小地图没有内容可显示，
        // 直接不画，不再画背景圆盘和 "无世界" 占位。进世界后自动恢复。
        return {};
    }
    const Layout l = layoutFor(painter, cfg);

    drawBackdrop(painter, l, cfg);
    // Bathymetry goes inside the backdrop and under every line work: it is the
    // map's paper, not an annotation on top of it. The rings and the crosshair
    // have to stay readable over it, which is why the fill is translucent and
    // the terrain layer is drawn first.
    TerrainCoverage coverage;
    if (cfg.showTerrain && terrain.valid) {
        coverage = drawTerrain(painter, l.cx, l.cy, l.radius, player.heading, player.location.X,
                               player.location.Y, player.location.Z, 0.0, cfg.rangeMetres(),
                               terrain, cfg);
    }
    drawRangeRings(painter, l, cfg);
    drawGrid(painter, l, cfg);

    // The trail goes on the map's paper and under every icon: it is history, and
    // a history that covers the beacon you are swimming towards is worse than no
    // history at all.
    drawTrail(painter, l, player, trail, cfg);

    // Markers go under the player arrow and the north marker: when three things
    // overlap at the centre, the one you are looking at is your own position.
    drawMarkers(painter, l, markers, player.heading, cfg);

    drawNorthMarker(painter, l, player, cfg);
    drawPlayerArrow(painter, l, cfg);
    drawScaleLabel(painter, l, cfg);
    drawReadout(painter, l, player, cfg);
    return coverage;
}

bool minimapScreenToWorld(const Painter& painter, const Config& cfg, float screenX, float screenY,
                          double heading, double* outDx, double* outDy) {
    if (outDx == nullptr || outDy == nullptr) {
        return false;
    }
    const Layout l = layoutFor(painter, cfg);
    const double dx = static_cast<double>(screenX) - l.cx;
    const double dy = static_cast<double>(screenY) - l.cy;
    if (!insideDisc(dx, dy, l.radius)) {
        return false;
    }
    // One scale for both directions: the disc is circular, so a separate X and Y
    // ratio would only be needed if the aspect were ever not 1:1 - and it is,
    // because the radius is a pixel count.
    const double rangeMetres = cfg.rangeMetres();
    const double pxPerMetre = l.radius > 0.0f ? l.radius / rangeMetres : 0.0;
    discToWorld(dx, dy, heading, pxPerMetre, outDx, outDy);
    return true;
}

bool minimapDiscGeometry(const Painter& painter, const Config& cfg, float* outCx, float* outCy,
                         float* outRadius) {
    if (outCx == nullptr || outCy == nullptr || outRadius == nullptr) {
        return false;
    }
    if (!cfg.visible) {
        return false;
    }
    const Layout l = layoutFor(painter, cfg);
    if (l.radius <= 0.0f) {
        return false;
    }
    *outCx = l.cx;
    *outCy = l.cy;
    *outRadius = l.radius;
    return true;
}

}  // namespace sn2mm