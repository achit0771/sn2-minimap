// bigmap.cpp - the fullscreen map.
//
// Three layers, drawn in this order:
//
//   1. a texture prepared on first open, or merged rectangles as a fallback;
//   2. the wiki's named points, as dots with a label when the view is close
//      enough for a label to mean something;
//   3. the player, the frame and the status line.
//
// Everything is south-up (matching the wiki map as displayed). The disc rotates
// because it answers "what is around me"; a reference map does not rotate.
//
// The player's own marks (ui/usermarks.h) are drawn between the wiki dots and the
// player: they are the only thing on this map that can be edited, so they sit on
// top of what cannot. A selected mark gets a ring around it, and the bottom strip
// gains a line of editing keys.
#include "ui/bigmap.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "render/mapasset.h"
#include "render/basemap_resources.h"
#include "ui/basemap.h"
#include "ui/bearing.h"
#include "ui/basemapgrid.h"
#include "ui/gamewindow.h"
#include "ui/mapprojection.h"
#include "ui/settings.h"
#include "ui/usermarks.h"
#include "util/log.h"

namespace sn2mm {

namespace {

BigMapState g_state;

// Zoom the last per-stage vertex breakdown was logged at. One line per zoom
// change, because the counts only move when the scale does and a per-frame line
// would bury the rest of the log.
double g_loggedStageMpp = -1.0;

// The panel: the client area, inset. A margin rather than full bleed so the
// frame is visible against the world behind it, and so the game's own HUD at the
// bottom does not sit exactly on the map's edge.
constexpr float kMarginPx = 48.0f;

// Block the basemap samples at, in pixels, before any coarsening. Same value and
// same reasoning as terrain_draw: a sample per 8 px is about the finest the baked
// rungs carry, and the merge below is what makes the count affordable rather than
// a coarse block.
constexpr float kBaseBlockPx = 8.0f;

// Coarsest block the retry loop will fall back to. At 64 px a 2560x1600 panel is
// 40x25 blocks - visibly chunky, but a fullscreen map of the whole island at that
// zoom has nothing finer to show anyway.
constexpr float kMaxBlockPx = 64.0f;

// Rectangles the basemap may spend in one frame.
//
// This is a vertex budget in disguise: every rectangle is 4 vertices, and the
// frame has 65535 of them in total because ImGui indexes with 16 bits. The
// game's renderer cannot lift that ceiling - it never declares
// ImGuiBackendFlags_RendererHasVtxOffset, so a split batch draws its later
// commands at the wrong offset and tears the panel (measured 2026-12-13; see
// beginFrame).
//
// The frame is shared: the panel's own background, the trail, 456 wiki points,
// the user marks, the status strip and the bearing bar all draw into the same
// list, and the game's HUD draws after. Measured on a 2560x1600 panel the
// basemap at 12000 rectangles was 44140 vertices and the whole frame 81058 -
// 15523 over the limit. 8000 is 32000 vertices for the terrain, which leaves
// the rest of the panel roughly 33000 to spend and keeps the total under the
// ceiling with margin.
constexpr int kMaxBasemapRects = 8000;

// Cells the sampling grid may hold. A 2560x1600 panel at 8 px is 64000 cells, so
// this only bites on absurd sizes; it is here so the retry loop cannot be handed
// a grid that takes longer to build than the frame it is drawn in.
constexpr double kMaxGridCells = 250000.0;

// How many times the block may be coarsened before giving up. Four steps of 1.5x
// is more than 5x the block, which is past kMaxBlockPx from any starting point.
constexpr int kMaxMergeAttempts = 6;

// How far in and out the wheel can go, in metres per pixel. The wide end shows
// the whole 3276 m square in a 1600 px panel with a little to spare; the close
// end is past the finest rung (1.6 m per texel), where zooming further would only
// enlarge texels.
// The basemap texture is 4096 texels over 3276.8 m, i.e. 0.8 m per texel. At
// 0.05 m per pixel one texel is blown up 16x, which reads as mush no matter how
// fine the asset is, so the zoom stops where the texture still has detail to
// show (one texel per four screen pixels).
constexpr double kMinMetresPerPixel = 0.2;
constexpr double kMaxMetresPerPixel = 3.0;

// One wheel notch multiplies the scale by this. 1.2 is about four notches per
// doubling: fast enough to traverse the map, slow enough not to overshoot a
// region.
constexpr double kZoomStep = 1.2;

// Zoom at which point labels start appearing, in metres per pixel. Above it the
// panel is showing kilometres and every label would collide with the next; below
// it there is room for names.
constexpr double kLabelMetresPerPixel = 0.9;

// How far the cursor may travel between press and release and still count as a
// click. The same number the pan uses to decide a drag has started, so the two
// tests cannot disagree about a single gesture: anything under this is a click,
// anything over it is a pan, and no press can be both.
constexpr float kClickSlopPx = 2.0f;

// The user mark's dot. Fixed, unlike the disc's markers, which scale with
// distance: this map has a single zoom and a mark is a place, not a contact.
constexpr float kUserMarkDotPx = 8.0f;

// Text on the map. The player compares against the game's own HUD line
// ("实验性版本", 22 px tall on a 2560x1600 window); the base font here is 13 px,
// so ~1.7x puts point names and the manage list at that size.
constexpr float kMapLabelScale = 1.7f;

// Vertices the game's own HUD and the loader draw after the big map in the same
// frame (measured 14k-15.7k on the shipped build). Text drawn by this panel
// must leave that much headroom alone: 65535 is the hard 16-bit index ceiling
// for the whole frame and overflow tears it.
constexpr int kHudVertexReserve = 16000;

// The panel, and the manage-marks column drawn over its right edge.
//
// The list is drawn over the map rather than beside it: shrinking the map would
// move every mark on screen and the panel is meant to be a tool opened over the
// map, not a different map. It does mean the column covers the right-hand part
// of the panel; a click there is consumed by the list, not by the map.
constexpr float kMarkListWidthPx = 460.0f;
constexpr float kMarkListRowPx = 38.0f;
constexpr float kMarkListStatusReservePx = 58.0f;
constexpr int kMarkListMaxRows = 15;
constexpr float kMarkListHeaderPx = 40.0f;
constexpr float kMarkListFooterPx = 46.0f;
constexpr float kMarkListFontScale = 1.7f;
constexpr float kMarkListDeleteW = 70.0f;
constexpr float kMarkListClearW = 220.0f;
constexpr unsigned long long kMarkListClearArmMs = 3000;  // "click again" window

struct Panel {
    float x0;
    float y0;
    float x1;
    float y1;
    // DPI factor for every pixel constant drawn on, or hit-tested against,
    // this panel. Stored on the panel so the draw path and the click path can
    // never compute different margins.
    float scale;
};

Panel panelFor(const Painter& painter) {
    const float s = resolveUiScale(settings().uiScale);
    const float m = kMarginPx * s;
    const float w = painter.width();
    const float h = painter.height();
    return Panel{m, m, w - m, h - m, s};
}

struct MarkListLayout {
    float x0;
    float y0;
    float x1;
    float y1;
    float listTop;
    float listBottom;
    int rowsVisible;
    float scale;
};

MarkListLayout markListLayout(const Panel& panel) {
    const float s = panel.scale;
    const float width = std::min(kMarkListWidthPx * s, (panel.x1 - panel.x0) * 0.5f);
    const float x0 = panel.x1 - width;
    const float y0 = panel.y0;
    const float x1 = panel.x1;
    const float header = kMarkListHeaderPx * s;
    const float footer = kMarkListFooterPx * s;
    const float rowPx = kMarkListRowPx * s;
    const float y1 = std::max(y0 + header + footer + rowPx,
                              panel.y1 - kMarkListStatusReservePx * s);
    const float listTop = y0 + header;
    const float listBottom = y1 - footer;
    int rows = static_cast<int>((listBottom - listTop) / rowPx);
    if (rows < 0) rows = 0;
    if (rows > kMarkListMaxRows) rows = kMarkListMaxRows;
    return MarkListLayout{x0, y0, x1, y1, listTop, listBottom, rows, s};
}

bool markListContains(const MarkListLayout& layout, float x, float y) {
    return x >= layout.x0 && x <= layout.x1 && y >= layout.y0 && y <= layout.y1;
}

// Row i's top edge on screen, or a huge value when it is scrolled out. The one
// place the list's geometry is written down, so draw and hit-test cannot drift.
float markListRowTop(const MarkListLayout& layout, int row, int scroll) {
    return layout.listTop + static_cast<float>(row - scroll) * kMarkListRowPx * layout.scale;
}

// Clamps scroll so the last page is always full where possible, and never
// leaves the list scrolled past its end after a delete.
void clampMarkListScroll(const MarkListLayout& layout) {
    const int count = userMarks().count();
    int maxScroll = count - layout.rowsVisible;
    if (maxScroll < 0) maxScroll = 0;
    if (g_state.markListScroll > maxScroll) g_state.markListScroll = maxScroll;
    if (g_state.markListScroll < 0) g_state.markListScroll = 0;
}

// The view's centre in world centimetres, resolved for this frame: a following
// view tracks the player, a panned one keeps what it was given.
void resolveCentre(const PlayerState& player, double* outX, double* outY) {
    if (g_state.followPlayer && player.valid) {
        g_state.centreX = player.location.X;
        g_state.centreY = player.location.Y;
    }
    *outX = g_state.centreX;
    *outY = g_state.centreY;
}

// The panel in the state's own terms, for the paths that have no Painter. Must
// match panelFor() exactly: a click that lands in a different rectangle from the
// one drawn is the classic hit-test drift, and it is invisible until someone
// clicks near the edge.
Panel panelFromState() {
    const float s = resolveUiScale(settings().uiScale);
    const float m = kMarginPx * s;
    return Panel{m, m, g_state.panelWidth - m, g_state.panelHeight - m, s};
}

void clampToMap() {
    // Keep the view centre on the wiki's square. Letting it wander off would
    // leave the panel an empty frame with no way back except the centre key,
    // which is a dead end a player reaches by dragging once too far.
    g_state.centreX = std::clamp(g_state.centreX, kMapMinX, kMapMaxX);
    g_state.centreY = std::clamp(g_state.centreY, kMapMinY, kMapMaxY);
}

double mipScaleFor(double metresPerPixel) { return metresPerPixel; }

// World <-> screen. The signs live in ui/mapprojection.h, together with why they
// are what they are; these two only add the panel's centre.
void worldToScreenImpl(double xCm, double yCm, double centreX, double centreY,
                       double metresPerPixel, const Panel& panel, float* outX, float* outY) {
    mapWorldToScreen(xCm, yCm, centreX, centreY, 1.0 / (metresPerPixel * 100.0),
                     (panel.x0 + panel.x1) * 0.5, (panel.y0 + panel.y1) * 0.5, outX, outY);
}

void screenToWorldImpl(float screenX, float screenY, double centreX, double centreY,
                       double metresPerPixel, const Panel& panel, double* outX, double* outY) {
    mapScreenToWorld(static_cast<double>(screenX), static_cast<double>(screenY), centreX, centreY,
                     metresPerPixel * 100.0, (panel.x0 + panel.x1) * 0.5,
                     (panel.y0 + panel.y1) * 0.5, outX, outY);
}

// The basemap: sample the panel into a block grid, then cover it with merged
// rectangles.
//
// History, because both earlier shapes are still visible in the code around it.
// The first version merged runs along each row; on this data (a photograph with
// a 64-colour palette whose coastline changes colour every few blocks) that was
// ~300 rectangles per row, and the panel held about 55 rows before ImGui's
// 16-bit index space ran out - the map stopped dead mid-screen.
//
// The second merged runs down each column instead, which fit much better, but
// measured 83694 vertices for one 2560x1600 panel: still over the 65535-index
// ceiling. Merging in two dimensions - take the run to the right, then extend
// that whole run downward while every cell still matches - is what tools/
// test_basemap.cpp checks and tools/test_basemap_asset.cpp measures on the real
// raster.
//
// That measurement is the reason the block size is not a constant. Against
// assets/sn2map.bin, 8 px blocks need about 8900 rectangles for the whole island
// at 3.00 m/px but about 25700 at 1.00 m/px: a close zoom shows a small patch of
// world at full detail, so it has *more* colour changes per screen, not fewer. A
// fixed block cannot satisfy both. So the block is chosen per view by the loop
// below, and the chosen one is remembered per zoom so a steady view does not pay
// for the search every frame.
//
// Two budgets, both real:
//   * ImGui indexes with 16 bits, one index per vertex, so the *frame* holds
//     16383 quads at most and the mod is not the only thing drawing. The
//     basemap therefore aims under kMaxBasemapRects and leaves the rest alone;
//   * when a grid is still over budget the fix is a coarser block, not a
//     shorter list: a truncated list is the black-bottom-half bug again.

// What the last successful pass needed, so the next frame starts there instead of
// re-searching from 8 px. Keyed on zoom only: panning keeps the colour statistics
// roughly constant (it shows neighbouring ground at the same scale), while zooming
// changes them by the factor the loop is compensating for.
struct BlockHint {
    double metresPerPixel = -1.0;
    double block = 0.0;
};
BlockHint g_blockHint;

// Picks a block size for this view and fills `rects`. Returns the rectangle count,
// or -1 if even the coarsest block was over budget. `cols`, `rows` and `block` are
// returned through the pointers because the draw pass needs the same geometry the
// merge used - deriving it again is how edges drift.
int planBasemap(const MapAsset& map, const Panel& panel, double centreX, double centreY,
                double metresPerPixel, std::vector<int16_t>& grid,
                std::vector<unsigned char>& marks, std::vector<MapRect>& rects, int* outCols,
                int* outRows, double* outBlock) {
    const double panelW = static_cast<double>(panel.x1 - panel.x0);
    const double panelH = static_cast<double>(panel.y1 - panel.y0);
    if (panelW <= 0.0 || panelH <= 0.0) {
        return -1;
    }

    // Start where the last pass at this zoom ended. Zoom changes continuously
    // under the wheel, so the hint only matches exactly on a settled view; a
    // stale hint is still a valid starting point, and the loop verifies it.
    double block = (g_blockHint.metresPerPixel == metresPerPixel && g_blockHint.block > 0.0)
                       ? g_blockHint.block
                       : kBaseBlockPx;

    // A very large panel would otherwise build a grid of millions of cells just
    // to throw it away, so the starting block also respects a cell cap.
    const double cellsAtStart = (panelW / block) * (panelH / block);
    if (cellsAtStart > kMaxGridCells) {
        block *= std::sqrt(cellsAtStart / kMaxGridCells);
    }

    const BasemapView view{panel.x0, panel.y0,     panel.x1,
                           panel.y1, centreX,      centreY,
                           metresPerPixel * 100.0};

    int count = -1;
    for (int attempt = 0; attempt < kMaxMergeAttempts; ++attempt) {
        const int cols = static_cast<int>(std::ceil(panelW / block));
        const int rows = static_cast<int>(std::ceil(panelH / block));
        if (cols <= 0 || rows <= 0) {
            return -1;
        }
        const size_t cells = static_cast<size_t>(cols) * static_cast<size_t>(rows);
        grid.resize(cells);
        marks.resize(cells);

        // One sample per block, at the block's centre (basemapFillGrid says why).
        const int mip = map.mipForBlockSize(mipScaleFor(metresPerPixel), block);
        basemapFillGrid(map, view, block, mip, cols, rows, grid.data());

        count = mergeRects(grid.data(), cols, rows, marks.data(), rects.data(), kMaxBasemapRects);
        *outCols = cols;
        *outRows = rows;
        *outBlock = block;
        if (count <= kMaxBasemapRects) {
            g_blockHint.metresPerPixel = metresPerPixel;
            g_blockHint.block = block;
            return count;
        }
        // Over budget: coarsen. Stepping by 1.5x rather than doubling keeps the
        // block as close to native as the budget allows - the difference between
        // 12 px and 16 px blocks is visible on a coastline.
        block *= 1.5;
        if (block > kMaxBlockPx) {
            block = kMaxBlockPx;
        }
    }
    return -1;
}

// The basemap as one textured quad.
//
// The texture covers the whole baked map, so the quad is the part of the panel
// the map actually reaches: intersect the panel with the map's footprint on
// screen and take UVs from that intersection. Clamping UVs instead would smear
// the edge texel across everything outside the map, which at the default zoom is
// most of the panel when the player is near a corner.
//
// Returns false when there is no texture, and the caller falls back to the
// rectangle path - the one this replaced, kept because a machine where
// RegisterTexture fails should still show a map.
bool drawBasemapTextured(Painter& p, const Panel& panel, double centreX, double centreY,
                         double metresPerPixel, std::uint64_t texture) {
    if (!texture) return false;

    const double cmPerPx = metresPerPixel * 100.0;
    const double screenCx = (panel.x0 + panel.x1) * 0.5;
    const double screenCy = (panel.y0 + panel.y1) * 0.5;

    // The map's footprint on screen, in the same space the panel uses.
    float mx0 = 0.0f;
    float my0 = 0.0f;
    float mx1 = 0.0f;
    float my1 = 0.0f;
    mapWorldToScreen(kMapMinX, kMapMinY, centreX, centreY, 1.0 / cmPerPx, screenCx, screenCy, &mx0,
                     &my0);
    mapWorldToScreen(kMapMaxX, kMapMaxY, centreX, centreY, 1.0 / cmPerPx, screenCx, screenCy, &mx1,
                     &my1);

    // South-up: world Y grows downward on screen, so the screen-Y pair arrives
    // reversed (minY is the bottom edge). Normalise before clipping.
    const float myTop = std::min(my0, my1);
    const float myBottom = std::max(my0, my1);
    const float x0 = std::max(panel.x0, mx0);
    const float y0 = std::max(panel.y0, myTop);
    const float x1 = std::min(panel.x1, mx1);
    const float y1 = std::min(panel.y1, myBottom);
    if (x1 <= x0 || y1 <= y0) {
        return true;  // the map is off screen entirely: nothing to draw, nothing to fix
    }

    // Back to world centimetres for the UVs. Row 0 of the image is the map's
    // largest Y (south), and the south-up view puts south at the top, so the
    // v term comes out 0 at y0 and 1 at y1 without a swap.
    double wx0 = 0.0;
    double wy0 = 0.0;
    double wx1 = 0.0;
    double wy1 = 0.0;
    mapScreenToWorld(x0, y0, centreX, centreY, cmPerPx, screenCx, screenCy, &wx0, &wy0);
    mapScreenToWorld(x1, y1, centreX, centreY, cmPerPx, screenCx, screenCy, &wx1, &wy1);

    const float u0 = static_cast<float>((wx0 - kMapMinX) / kMapExtentCm);
    const float u1 = static_cast<float>((wx1 - kMapMinX) / kMapExtentCm);
    const float v0 = static_cast<float>((kMapMaxY - wy0) / kMapExtentCm);
    const float v1 = static_cast<float>((kMapMaxY - wy1) / kMapExtentCm);

    p.image(texture, x0, y0, x1, y1, u0, v0, u1, v1);
    return true;
}

void drawBasemap(Painter& p, const Panel& panel, double centreX, double centreY,
                 double metresPerPixel, const BasemapSnapshot& view) {
    if (!view.asset) {
        const char* message = view.stage == BasemapStage::Unavailable
                                  ? "底图不可用，请检查 sn2map.bin"
                                  : "正在加载底图…";
        const float size = p.baseTextSize() * 1.4f * panel.scale;
        const float x = (panel.x0 + panel.x1 - p.textCjkWidth(message, size)) * 0.5f;
        p.textCjk(x, panel.y0 + 36.0f * panel.scale, 0xFFEEE8D0u, message, size);
        return;
    }

    const MapAsset& map = *view.asset;
    if (drawBasemapTextured(p, panel, centreX, centreY, metresPerPixel, view.texture)) {
        static double loggedTexturedMpp = -1.0;
        if (loggedTexturedMpp != metresPerPixel) {
            loggedTexturedMpp = metresPerPixel;
            const int texels = view.texels;
            SN2MM_DEBUG("basemap: %.2f m/px, textured %dx%d (%.2f m per texel)", metresPerPixel,
                        texels, texels,
                        kMapExtentCm / static_cast<double>(texels) / 100.0);
        }
        return;
    }

    // Scratch for the grid and the merge. Static because this runs per frame and
    // the buffers are hundreds of kilobytes; resized rather than freed so the
    // steady state allocates nothing.
    static std::vector<int16_t> grid;
    static std::vector<unsigned char> marks;
    static std::vector<MapRect> rects(kMaxBasemapRects);

    int cols = 0;
    int rows = 0;
    double block = kBaseBlockPx;
    const int count =
        planBasemap(map, panel, centreX, centreY, metresPerPixel, grid, marks, rects, &cols, &rows,
                    &block);

    if (count < 0) {
        // Even the coarsest grid did not fit. Drawing the first kMaxBasemapRects
        // would paint the top of the panel and leave the rest as background, so
        // nothing is drawn and the log says why once.
        static bool warned = false;
        if (!warned) {
            warned = true;
            SN2MM_WARN("basemap over budget %d even at %.0f px blocks; not drawn", kMaxBasemapRects,
                       block);
        }
        return;
    }
    if (count == 0) {
        return;
    }

    // Edges come from the same block and origin the merge used, so adjacent
    // rectangles share an edge exactly and no seam shows between them.
    for (int k = 0; k < count; ++k) {
        const MapRect& r = rects[static_cast<size_t>(k)];
        const float x0 = static_cast<float>(static_cast<double>(panel.x0) + r.x * block);
        const float y0 = static_cast<float>(static_cast<double>(panel.y0) + r.y * block);
        const float x1 = std::min(
            static_cast<float>(static_cast<double>(panel.x0) + (r.x + r.w) * block), panel.x1);
        const float y1 = std::min(
            static_cast<float>(static_cast<double>(panel.y0) + (r.y + r.h) * block), panel.y1);
        p.rectFilled(x0, y0, x1, y1, map.paletteColour(r.index));
    }

    // One line per zoom change, not per frame: this is the number that decides
    // whether the map is chunky, and it is otherwise invisible.
    static double loggedMpp = -1.0;
    if (loggedMpp != metresPerPixel) {
        loggedMpp = metresPerPixel;
        SN2MM_DEBUG("basemap: %.2f m/px, %.1f px blocks, %d rects (%dx%d)", metresPerPixel, block,
                    count, cols, rows);
    }
}

// A marker dot plus, when the view is close enough, its name.
// The player's recent track, over the basemap and under every point.
//
// Unlike the disc, this map has no clipping circle: the trail is clipped to the
// panel rectangle, which is also the basemap's own extent, so the line stops at
// the frame instead of running into the status strip.
//
// The colour is deliberately the same as the disc's and deliberately not fully
// opaque: over the basemap a solid line hides the terrain it crosses, and the
// terrain is the reason the map exists.
void drawTrail(Painter& p, const Panel& panel, const PlayerState& player, const TrailSnapshot& trail,
               double centreX, double centreY, double metresPerPixel, const Config& cfg) {
    if (!cfg.showTrail || !cfg.trailOnBigMap || trail.count < 2 || !player.valid) {
        return;
    }
    if (metresPerPixel <= 0.0) {
        return;
    }

    ImVec2 previous;
    bool havePrevious = false;
    for (int i = 0; i < trail.count; ++i) {
        const TrailPosition& pt = trail.points[i];
        float sx = 0.0f;
        float sy = 0.0f;
        worldToScreenImpl(pt.xCm, pt.yCm, centreX, centreY, metresPerPixel, panel, &sx, &sy);
        const ImVec2 current = ImVec2(sx, sy);
        if (!havePrevious) {
            previous = current;
            havePrevious = true;
            continue;
        }
        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = 0.0f;
        float y1 = 0.0f;
        if (clipSegmentToRect(static_cast<double>(previous.x), static_cast<double>(previous.y),
                              static_cast<double>(current.x), static_cast<double>(current.y),
                              static_cast<double>(panel.x0), static_cast<double>(panel.y0),
                              static_cast<double>(panel.x1), static_cast<double>(panel.y1), &x0,
                              &y0, &x1, &y1)) {
            p.line(x0, y0, x1, y1, cfg.colTrail, 2.0f * panel.scale);
        }
        previous = current;
    }
}

// Wiki point Y, mirrored about the map's horizontal mid-line for display.
//
// The basemap was changed to south-up and the user reports the wiki points did
// not follow it; flipping the draw-time Y here mirrors only the wiki overlay
// without touching the baked world coordinates in assets/sn2map.bin. The
// projection and every other layer keep using the real world Y.
static double mirroredWikiY(double yCm) {
    return kMapMinY + kMapMaxY - yCm;
}

void drawWikiPoints(Painter& p, const Panel& panel, double centreX, double centreY,
                    double metresPerPixel, const Config& cfg, const MapAsset& map) {
    if (!cfg.bigMapShowPoints) return;

    const bool label = metresPerPixel <= kLabelMetresPerPixel;
    const float s = panel.scale;
    const float size = p.baseTextSize() * kMapLabelScale * s;
    int drawn = 0;

    // Every label costs roughly 600 vertices at 13 px (CJK text path rasterises
    // each glyph through GDI and emits one rectangle per horizontal pixel run).
    // The labels are scaled to kMapLabelScale (1.7x), and the run count grows
    // with the glyph area, so the cost scales with the SQUARE of the scale:
    // 700 * 1.7^2 ~= 2023 per 4-glyph label (measured: 2030 at 22 px).
    // The frame after the big map still draws the game's HUD and the loader -
    // measured 14k-15.7k vertices - so that headroom is reserved and never
    // handed to labels: without it the frame overflows 65535 and tears.
    const float scaledLabel = kMapLabelScale * s;
    const int labelVertexCost = static_cast<int>(700.0f * scaledLabel * scaledLabel);
    int labelBudget = cfg.bigMapMaxLabels;
    const int headroom = p.vertexHeadroom() - kHudVertexReserve;
    if (headroom > 0) {
        labelBudget = std::min(labelBudget, headroom / labelVertexCost);
    } else {
        labelBudget = 0;
    }

    for (const MapPoint& point : map.points()) {
        float sx = 0.0f;
        float sy = 0.0f;
        worldToScreenImpl(point.xCm, mirroredWikiY(point.yCm), centreX, centreY, metresPerPixel,
                          panel, &sx, &sy);
        // Inside the panel only: the panel is the map, and a dot outside it
        // would be drawn over the game.
        if (sx < panel.x0 || sx > panel.x1 || sy < panel.y0 || sy > panel.y1) {
            continue;
        }
        const uint32_t colour = kMapCategoryColour[point.category < kMapCategoryCount
                                                       ? point.category
                                                       : (kMapCategoryCount - 1)];
        // Filled only. The 1 px dark ring that used to follow this cost about
        // 40 vertices per point - a polyline of ~21 segments at 2 vertices each,
        // 456 points, roughly 20000 vertices for the frame. That was a third of
        // the panel's budget spent on an outline nobody can resolve at 3 px, and
        // it is what pushed the frame past ImGui's 16-bit index limit. The
        // colour alone separates a point from the basemap.
        p.circleFilled(sx, sy, 3.0f * s, colour);

        if (label && drawn < labelBudget &&
            p.vertexHeadroom() - kHudVertexReserve >= p.textCjkVertexEstimate(point.name.c_str(), size)) {
            p.textCjk(sx + 5.0f * s, sy - size * 0.5f, 0xFFE8E8E8u, point.name.c_str(), size);
            ++drawn;
        }
    }
}

// The player's own marks: a filled dot in the mark's own colour, a dark outline so
// it reads against the basemap's own colours, and a name when the view is close
// enough. The selected one is ringed rather than tinted - a tint would be
// indistinguishable from picking a different colour, which is a thing this map
// actually lets you do.
void drawUserMarks(Painter& p, const Panel& panel, double centreX, double centreY,
                   double metresPerPixel, const Config& cfg) {
    if (!cfg.bigMapShowUserMarks) {
        return;
    }
    const UserMarkStore& store = userMarks();
    if (store.count() <= 0) {
        return;
    }

    const bool label = metresPerPixel <= kLabelMetresPerPixel;
    const float s = panel.scale;
    const float size = p.baseTextSize() * kMapLabelScale * s;
    const float dotR = kUserMarkDotPx * s;

    for (int i = 0; i < store.count(); ++i) {
        const UserMark& mark = store.at(i);
        float sx = 0.0f;
        float sy = 0.0f;
        worldToScreenImpl(mark.xCm, mark.yCm, centreX, centreY, metresPerPixel, panel, &sx, &sy);
        // Marks outside the panel are skipped rather than clamped: a clamped dot
        // would claim there is something at the edge, and the edge is not where
        // the mark is.
        if (sx < panel.x0 || sx > panel.x1 || sy < panel.y0 || sy > panel.y1) {
            continue;
        }
        const uint32_t colour = kUserMarkColour[mark.colour < kUserMarkColourCount
                                                   ? mark.colour
                                                   : (kUserMarkColourCount - 1)];
        p.circleFilled(sx, sy, dotR, colour);
        p.circle(sx, sy, dotR, 0xFF101010u, 1.5f * s);

        if (i == g_state.selected) {
            p.circle(sx, sy, dotR + 4.0f * s, 0xFFFFFFFFu, 2.0f * s);
        }

        if (label &&
            p.vertexHeadroom() - kHudVertexReserve >=
                p.textCjkVertexEstimate(kUserMarkLabel[mark.label < kUserMarkLabelCount
                                                           ? mark.label
                                                           : (kUserMarkLabelCount - 1)], size)) {
            const char* name = kUserMarkLabel[mark.label < kUserMarkLabelCount
                                                  ? mark.label
                                                  : (kUserMarkLabelCount - 1)];
            p.textCjk(sx + dotR + 3.0f * s, sy - size * 0.5f, colour, name, size);
        }
    }
}

void drawPlayer(Painter& p, const Panel& panel, const PlayerState& player, double centreX,
                double centreY, double metresPerPixel, const Config& cfg) {
    if (!player.valid) {
        return;
    }
    float sx = 0.0f;
    float sy = 0.0f;
    worldToScreenImpl(player.location.X, player.location.Y, centreX, centreY, metresPerPixel, panel,
                      &sx, &sy);
    const float s = panel.scale;
    if (sx < panel.x0 || sx > panel.x1 || sy < panel.y0 || sy > panel.y1) {
        // Off-panel: pin the arrow to the edge with a hollow ring so the player
        // can still see which way they are, which is the one thing a panned map
        // otherwise loses.
        sx = std::clamp(sx, panel.x0 + 8.0f * s, panel.x1 - 8.0f * s);
        sy = std::clamp(sy, panel.y0 + 8.0f * s, panel.y1 - 8.0f * s);
        p.circle(sx, sy, 6.0f * s, cfg.colPlayer, 2.0f * s);
        return;
    }
    // Same arrow as the disc, in map orientation: the heading is a world angle and
    // the map is south-up, so the arrow's world Y is negated for the screen.
    //
    // The arrow is built in world axes and then squashed through the same sign
    // the projection uses, rather than written as screen offsets by hand. That is
    // not stylistic: the hand-written version is what kept the arrow pointing
    // south after the projection was fixed, because its "- sin" was the same
    // assumption as the old "- (yCm - centreY)".
    const double h = player.heading;
    const float tipX = static_cast<float>(sx + std::cos(h) * 10.0 * s);
    const float tipY = static_cast<float>(sy - std::sin(h) * 10.0 * s);
    const float leftX = static_cast<float>(sx + std::cos(h + 2.5) * 7.0 * s);
    const float leftY = static_cast<float>(sy - std::sin(h + 2.5) * 7.0 * s);
    const float rightX = static_cast<float>(sx + std::cos(h - 2.5) * 7.0 * s);
    const float rightY = static_cast<float>(sy - std::sin(h - 2.5) * 7.0 * s);
    p.triangleFilled(tipX, tipY, leftX, leftY, rightX, rightY, cfg.colPlayer);
    p.circle(sx, sy, 2.0f * s, 0xFF000000u);
}

// Bearing and distance to the thing the player is heading for: the selected
// mark when there is one, otherwise the nearest game marker. Drawn top-left
// inside the frame rather than on the bottom strip, because the strip is where
// the editing keys live and this line is read while swimming, not while editing.
//
// The bearing is printed twice on purpose: whole degrees and a 16-point name.
// "037" is what a compass HUD shows and what a player repeats; "NNE" is what
// they act on without counting.
void drawBearing(Painter& p, const Panel& panel, const PlayerState& player,
                 const MarkerSnapshot& markers, const Config& cfg) {
    if (!cfg.bigMapShowBearing || !player.valid) {
        return;
    }

    BearingReadout readout;
    const UserMarkStore& store = userMarks();
    const bool haveSelection = g_state.selected >= 0 && g_state.selected < store.count();
    if (haveSelection) {
        const UserMark& mark = store.at(g_state.selected);
        readout = pointReadout(player.location.X, player.location.Y, mark.xCm, mark.yCm);
    } else {
        // The line must not point at a layer the map is not drawing. Teammates
        // default to off, so without this the strip could read "teammate 120 m"
        // while nothing is on the map at 120 m.
        MarkerKindFilter filter;
        filter.show[static_cast<int>(MarkerKind::Beacon)] = cfg.showBeacons;
        filter.show[static_cast<int>(MarkerKind::Vehicle)] = cfg.showVehicles;
        filter.show[static_cast<int>(MarkerKind::Base)] = cfg.showBases;
        filter.show[static_cast<int>(MarkerKind::Teammate)] = cfg.showTeammates;
        readout = nearestMarkerReadout(markers.markers, markers.count, player.location.X,
                                       player.location.Y, &filter);
    }

    const float s = panel.scale;
    const float size = p.baseTextSize() * 1.2f * s;
    char line[160];
    if (!readout.valid) {
        // Worth saying rather than leaving the line blank: an empty line reads as
        // "the feature is broken", and the honest state is "nothing is scanned".
        std::snprintf(line, sizeof(line), "附近没有信标、载具或基地");
        p.textCjk(panel.x0 + 12.0f * s, panel.y0 + 10.0f * s, cfg.colMarkerText, line, size);
        return;
    }

    const int bearing = static_cast<int>(readout.bearingDeg + 0.5) % 360;
    if (haveSelection) {
        const UserMark& mark = store.at(g_state.selected);
        const int labelIndex =
            mark.label < kUserMarkLabelCount ? mark.label : (kUserMarkLabelCount - 1);
        std::snprintf(line, sizeof(line), "%s   %03d %s   %.0f 米", kUserMarkLabel[labelIndex],
                      bearing, compassPoint(readout.bearingDeg), readout.distanceMetres);
    } else {
        std::snprintf(line, sizeof(line), "%s   %03d %s   %.0f 米", markerKindName(readout.kind),
                      bearing, compassPoint(readout.bearingDeg), readout.distanceMetres);
    }
    p.textCjk(panel.x0 + 12.0f * s, panel.y0 + 10.0f * s, cfg.colText, line, size);
}

void drawStatus(Painter& p, const Panel& panel, const PlayerState& player, double centreX,
                double centreY, double metresPerPixel, const Config& cfg) {
    const float s = panel.scale;
    const float size = p.baseTextSize() * 1.1f * s;
    const UserMarkStore& store = userMarks();
    const bool haveSelection = g_state.selected >= 0 && g_state.selected < store.count();

    // Two lines when a mark is selected, one otherwise: the view keys are always
    // worth showing, the editing keys only while there is something to edit.
    const float lineHeight = size + 4.0f * s;
    const float strip = haveSelection ? (lineHeight * 2.0f + 12.0f * s) : (lineHeight + 12.0f * s);

    // A strip along the bottom inside the frame, so it never covers the map's
    // own content at the top where the interesting coast usually is.
    p.rectFilled(panel.x0, panel.y1 - strip, panel.x1, panel.y1, 0xC0100A08u);

    char line[224];
    const double spanM = (panel.x1 - panel.x0) * metresPerPixel;
    std::snprintf(line, sizeof(line),
                  "M  关闭     滚轮  缩放     拖拽  平移     C  回到我    点击  插标记"
                  "     L  标记列表     横向 %.0f 米",
                  spanM);
    p.textCjk(panel.x0 + 12.0f * s, panel.y1 - strip + 6.0f * s, cfg.colText, line, size);

    if (player.valid) {
        // The save name is on this line because it is the one fact about the marks
        // that cannot be seen on the map: a mark written to the wrong save looks
        // exactly like a mark that saved correctly until the save is reloaded.
        char where[160];
        std::snprintf(where, sizeof(where), "X %.0f  Y %.0f   %s   存档 %s", centreX / 100.0,
                      centreY / 100.0, g_state.followPlayer ? "跟随" : "手动",
                      store.saveId());
        const float w = p.textCjkWidth(where, size);
        p.textCjk(panel.x1 - 12.0f * s - w, panel.y1 - strip + 6.0f * s, cfg.colText, where, size);
    }

    if (haveSelection) {
        const UserMark& mark = store.at(g_state.selected);
        const int labelIndex = mark.label < kUserMarkLabelCount ? mark.label : (kUserMarkLabelCount - 1);
        const int colourIndex =
            mark.colour < kUserMarkColourCount ? mark.colour : (kUserMarkColourCount - 1);
        char hex[16];
        formatColourHex(kUserMarkColour[colourIndex], hex, static_cast<int>(sizeof(hex)));
        char edit[224];
        std::snprintf(edit, sizeof(edit),
                      "#%d  %s  %s     R  改名     F  换色     Delete  删除     Esc  完成"
                      "     共 %d 个标记",
                      g_state.selected, kUserMarkLabel[labelIndex], hex, store.count());
        p.textCjk(panel.x0 + 12.0f * s, panel.y1 - strip + lineHeight + 6.0f * s, cfg.colText, edit,
                  size);
    }
}

// The manage-marks column: one row per mark with its colour, name and
// coordinates, a delete button on each row, and a clear-all button in the
// footer. Drawn last so it sits above the map, the frame and the status strip.
void drawMarkList(Painter& p, const Panel& panel, const Config& cfg) {
    if (!g_state.markListOpen) {
        return;
    }
    const MarkListLayout layout = markListLayout(panel);
    clampMarkListScroll(layout);
    const UserMarkStore& store = userMarks();
    const float s = panel.scale;
    const float size = p.baseTextSize() * kMarkListFontScale * s;
    const float small = p.baseTextSize() * kMarkListFontScale * s;

    p.rectFilled(layout.x0, layout.y0, layout.x1, layout.y1, 0xF0101418u);
    p.rect(layout.x0, layout.y0, layout.x1, layout.y1, cfg.colBorder, 2.0f * s);

    char head[96];
    std::snprintf(head, sizeof(head), "坐标点管理  共 %d 个", store.count());
    p.textCjk(layout.x0 + 10.0f * s, layout.y0 + 9.0f * s, cfg.colText, head, size);

    // Rows. Out-of-view rows are skipped rather than clipped: the list can hold
    // 200 marks and drawing them all would spend the frame's vertex budget.
    for (int row = 0; row < layout.rowsVisible; ++row) {
        const int index = g_state.markListScroll + row;
        if (index >= store.count()) {
            break;
        }
        const float top = markListRowTop(layout, index, g_state.markListScroll);
        const float bottom = top + kMarkListRowPx * s;
        const UserMark& mark = store.at(index);
        const uint32_t colour = kUserMarkColour[mark.colour < kUserMarkColourCount
                                                   ? mark.colour
                                                   : (kUserMarkColourCount - 1)];
        const int labelIndex =
            mark.label < kUserMarkLabelCount ? mark.label : (kUserMarkLabelCount - 1);

        if (index == g_state.selected) {
            p.rectFilled(layout.x0 + 2.0f * s, top, layout.x1 - 2.0f * s, bottom, 0xFF2A3A44u);
        }
        const float cy = top + kMarkListRowPx * s * 0.5f;
        p.circleFilled(layout.x0 + 20.0f * s, cy, 8.0f * s, colour);
        p.circle(layout.x0 + 20.0f * s, cy, 8.0f * s, 0xFF101010u, 1.5f * s);

        char rowLine[160];
        std::snprintf(rowLine, sizeof(rowLine), "#%d %s  %.0f, %.0f", index,
                      kUserMarkLabel[labelIndex], mark.xCm / 100.0, mark.yCm / 100.0);
        p.textCjk(layout.x0 + 34.0f * s, top + 8.0f * s, cfg.colText, rowLine, small);

        // The delete button is a fixed slot at the right edge of the row.
        const float bx0 = layout.x1 - (kMarkListDeleteW + 8.0f) * s;
        const float bx1 = layout.x1 - 8.0f * s;
        p.rectFilled(bx0, top + 3.0f * s, bx1, bottom - 3.0f * s, 0xFF3A1A1Au);
        p.rect(bx0, top + 3.0f * s, bx1, bottom - 3.0f * s, 0xFF905050u, 1.0f);
        const float delW = p.textCjkWidth("删除", small);
        p.textCjk(bx0 + (kMarkListDeleteW * s - delW) * 0.5f, top + 8.0f * s, 0xFFE0A0A0u, "删除",
                  small);
    }

    // The manage-marks column's footer button (clear all). Its geometry is fixed
    // so the click path can hit-test it without asking for a text measurement.
    const float clearX0 = layout.x0 + 8.0f * s;
    const float clearX1 = clearX0 + kMarkListClearW * s;
    const float clearY0 = layout.y1 - kMarkListFooterPx * s + 3.0f * s;
    const float clearY1 = layout.y1 - 6.0f * s;
    const bool armed = g_state.markListClearUntil != 0 &&
                       GetTickCount64() < g_state.markListClearUntil;
    const uint32_t clearFill = armed ? 0xFF6A2020u : 0xFF2A2020u;
    const uint32_t clearBorder = armed ? 0xFFE06060u : 0xFF705050u;
    p.rectFilled(clearX0, clearY0, clearX1, clearY1, clearFill);
    p.rect(clearX0, clearY0, clearX1, clearY1, clearBorder, 1.0f);
    const char* clearLabel = armed ? "确认清空" : nullptr;
    char clearText[64];
    if (!armed) {
        std::snprintf(clearText, sizeof(clearText), "清空全部 (%d)", store.count());
        clearLabel = clearText;
    }
    const float clearW = p.textCjkWidth(clearLabel, small);
    p.textCjk(clearX0 + (kMarkListClearW * s - clearW) * 0.5f, clearY0 + 7.0f * s,
              armed ? 0xFFFFD0D0u : 0xFFE0C0C0u, clearLabel, small);

    if (store.count() > layout.rowsVisible) {
        char page[48];
        std::snprintf(page, sizeof(page), "%d-%d / %d",
                      g_state.markListScroll + 1,
                      std::min(store.count(), g_state.markListScroll + layout.rowsVisible),
                      store.count());
        const float w = p.textCjkWidth(page, small);
        p.textCjk(layout.x1 - 10.0f * s - w, clearY0 + 7.0f * s, cfg.colText, page, small);
    }
}

// What a click inside the manage-marks column hit. Returns true when the click
// belonged to the list (and must not fall through to the map, which would drop a
// new mark underneath the panel).
bool markListClick(const Panel& panel, float x, float y) {
    if (!g_state.markListOpen) {
        return false;
    }
    const MarkListLayout layout = markListLayout(panel);
    if (!markListContains(layout, x, y)) {
        return false;
    }
    clampMarkListScroll(layout);
    const unsigned long long now = GetTickCount64();
    const float s = layout.scale;

    // The clear-all button: first click arms, a second click within the window
    // clears. A single click must not erase 200 marks by accident.
    const float clearX0 = layout.x0 + 8.0f * s;
    const float clearX1 = clearX0 + kMarkListClearW * s;
    const float clearY0 = layout.y1 - kMarkListFooterPx * s + 3.0f * s;
    const float clearY1 = layout.y1 - 6.0f * s;
    if (x >= clearX0 && x <= clearX1 && y >= clearY0 && y <= clearY1) {
        if (g_state.markListClearUntil != 0 && now < g_state.markListClearUntil) {
            const int removed = userMarks().clear();
            g_state.selected = -1;
            g_state.markListScroll = 0;
            g_state.markListClearUntil = 0;
            SN2MM_INFO("marks: clear all removed %d", removed);
        } else {
            g_state.markListClearUntil = now + kMarkListClearArmMs;
            SN2MM_INFO("marks: clear all armed for %llu ms", kMarkListClearArmMs);
        }
        return true;
    }
    // Clicking elsewhere cancels a pending clear.
    g_state.markListClearUntil = 0;

    if (y < layout.listTop || y > layout.listBottom) {
        return true;  // header, footer margin: swallow, nothing to do
    }
    const int row = static_cast<int>((y - layout.listTop) / (kMarkListRowPx * s));
    const int index = g_state.markListScroll + row;
    if (row < 0 || row >= layout.rowsVisible || index >= userMarks().count()) {
        return true;
    }
    const float top = markListRowTop(layout, index, g_state.markListScroll);
    const float bx0 = layout.x1 - (kMarkListDeleteW + 8.0f) * s;
    const float bx1 = layout.x1 - 8.0f * s;
    if (x >= bx0 && x <= bx1 && y >= top && y <= top + kMarkListRowPx * s) {
        userMarks().remove(index);
        if (g_state.selected == index) {
            g_state.selected = -1;
        } else if (g_state.selected > index) {
            --g_state.selected;  // everything after the hole shifted down
        }
        clampMarkListScroll(layout);
        SN2MM_INFO("marks: removed #%d (list)", index);
        return true;
    }
    g_state.selected = index;
    SN2MM_INFO("marks: selected #%d (list)", index);
    return true;
}

void markListWheel(const Panel& panel, float x, float y, float wheel) {
    if (!g_state.markListOpen || wheel == 0.0f) {
        return;
    }
    const MarkListLayout layout = markListLayout(panel);
    if (!markListContains(layout, x, y)) {
        return;
    }
    const int step = wheel > 0.0f ? -1 : 1;
    g_state.markListScroll += step;
    clampMarkListScroll(layout);
}

}  // namespace

// Defined with the rest of the key polling, below: it clears the latched
// press bits that accumulated while the map was closed.
void drainMarkKeys();

BigMapState& bigMap() { return g_state; }

bool bigMapIsOpen() { return g_state.open; }

void bigMapToggle() {
    g_state.open = !g_state.open;
    if (g_state.open) {
        // Start where the player is, every time. A map that reopened where it was
        // last left would be a map the player has to re-find themselves on, and
        // the one question the key answers is "where am I".
        g_state.followPlayer = true;
        g_state.dragging = false;
        g_state.pressedCount = 0;
        // A selection does not survive the map closing: it is a transient editing
        // target, and reopening the map to a mark still ringed with its key hints
        // would suggest a mode the player never entered.
        g_state.selected = -1;
        g_state.markListOpen = false;
        g_state.markListScroll = 0;
        g_state.markListClearUntil = 0;
        if (g_state.metresPerPixel <= 0.0) {
            g_state.metresPerPixel = 1.0;
        }
        // Nothing pressed while the map was closed may act on it now (see
        // drainMarkKeys). Done here, on the opening edge, so the very first frame
        // that polls the mark keys sees only presses made since the map came up.
        drainMarkKeys();
        SN2MM_INFO("big map opened at %.3f m/px", g_state.metresPerPixel);
        basemapResources().request(settings().bigMapTextureSize);
    } else {
        g_state.dragging = false;
        SN2MM_INFO("big map closed");
    }
}

void bigMapTick(const PointerState& pointer, const PlayerState& player) {
    if (!g_state.open) {
        return;
    }
    // Scale this frame comes from: only the pixel constants (drag slop) below
    // need it, but it must be the same one the panel was drawn with.
    const float uiScale = resolveUiScale(settings().uiScale);
    if (g_state.markListOpen && pointer.valid) {
        // A wheel over the list scrolls it and must not zoom the map underneath,
        // so this is checked before the map's own wheel handling.
        if (pointer.wheel != 0.0f) {
            const Panel panel = panelFromState();
            markListWheel(panel, pointer.x, pointer.y, pointer.wheel);
        }
    }

    // Zoom first: the pan below is expressed in pixels and converted with the
    // scale, so acting on the new scale for this frame's motion is the ordering a
    // player expects (they scroll and drag in the same gesture).
    if (pointer.valid && pointer.wheel != 0.0f) {
        const Panel panel = panelFromState();
        if (!(g_state.markListOpen && markListContains(markListLayout(panel), pointer.x, pointer.y))) {
            g_state.metresPerPixel *= std::pow(kZoomStep, -static_cast<double>(pointer.wheel));
            g_state.metresPerPixel =
                std::clamp(g_state.metresPerPixel, kMinMetresPerPixel, kMaxMetresPerPixel);
        }
        // Zoom is about the centre, not the cursor. Cursor-anchored zoom needs
        // the pointer to stay put while the wheel turns, which is true on a
        // trackpad and not on a mouse; centring is the behaviour that is never
        // surprising.
    }

    if (!pointer.valid) {
        // The pointer is not over the game, so every button bit was cleared by
        // the poll. A drag in progress is abandoned rather than kept: resuming
        // from a stale press point would pan by however far the cursor travelled
        // while it was somewhere else.
        g_state.dragging = false;
        return;
    }

    if (pointer.pressed[0]) {
        // A press inside the manage-marks column belongs to the list, not the
        // map: without this, clicking a row's delete button would also start a
        // pan and drop a mark on release.
        const Panel panel = panelFromState();
        if (g_state.markListOpen && markListContains(markListLayout(panel), pointer.x, pointer.y)) {
            g_state.pressedCount = -1;  // marks a press owned by the list
            g_state.dragging = false;
            g_state.pressX = pointer.x;
            g_state.pressY = pointer.y;
            g_state.clickPending = false;
            g_state.clickListOwned = true;
            return;
        }
        g_state.clickListOwned = false;
        g_state.dragging = true;
        g_state.dragStartX = pointer.x;
        g_state.dragStartY = pointer.y;
        // The press point is kept separately from the pan's own start because the
        // click path needs it after this function has already forgotten the drag.
        g_state.pressX = pointer.x;
        g_state.pressY = pointer.y;
        resolveCentre(player, &g_state.dragStartCentreX, &g_state.dragStartCentreY);
    }
    if (pointer.down[0] && g_state.dragging) {
        // Pan from the press point rather than integrating per-frame deltas: a
        // dropped frame then costs nothing, and the map cannot drift away from
        // the cursor.
        const double cmPerPx = g_state.metresPerPixel * 100.0;
        g_state.centreX =
            g_state.dragStartCentreX - (static_cast<double>(pointer.x) - g_state.dragStartX) * cmPerPx;
        // Plus: screen Y grows as world Y shrinks now (south-up, see
        // ui/mapprojection.h), so moving the cursor down pulls the view centre
        // toward +Y to make the map follow the cursor.
        g_state.centreY =
            g_state.dragStartCentreY + (static_cast<double>(pointer.y) - g_state.dragStartY) * cmPerPx;
        if (std::fabs(pointer.x - g_state.dragStartX) > kClickSlopPx * uiScale ||
            std::fabs(pointer.y - g_state.dragStartY) > kClickSlopPx * uiScale) {
            // Only a drag that actually moved stops the follow. A click that
            // jitters by a pixel is still a click.
            g_state.followPlayer = false;
        }
        clampToMap();
    }
    if (!pointer.down[0]) {
        if (g_state.dragging) {
            // Released. Whether that was a click or a pan is decided by how far
            // the cursor travelled, which is the same test the pan above uses to
            // stop following - so one gesture cannot be read as both.
            const float movedX = std::fabs(pointer.x - g_state.pressX);
            const float movedY = std::fabs(pointer.y - g_state.pressY);
            if (movedX <= kClickSlopPx * uiScale && movedY <= kClickSlopPx * uiScale) {
                g_state.clickPending = true;
                g_state.clickX = pointer.x;
                g_state.clickY = pointer.y;
            }
        } else if (g_state.clickListOwned) {
            // A press that started inside the mark list: its release is a list
            // click (row select/delete/clear-all), never a map click - even if
            // the cursor drifted off the column before release.
            g_state.clickPending = true;
            g_state.clickX = pointer.x;
            g_state.clickY = pointer.y;
            g_state.clickListOwned = false;
            g_state.clickFromList = true;
        }
        g_state.dragging = false;
    }
}

void bigMapDraw(Painter& painter, const PlayerState& player, const MarkerSnapshot& markers,
                const TrailSnapshot& trail, const Config& cfg) {
    if (!g_state.open || !painter.ready()) {
        return;
    }
    const Panel panel = panelFor(painter);
    g_state.panelWidth = painter.width();
    g_state.panelHeight = painter.height();

    // The frame is opaque: a map read against the game's own lighting is a map
    // whose colours change as you swim.
    painter.rectFilled(panel.x0, panel.y0, panel.x1, panel.y1, 0xFF0A1620u);

    double centreX = 0.0;
    double centreY = 0.0;
    resolveCentre(player, &centreX, &centreY);
    if (g_state.followPlayer) {
        clampToMap();
    }

    // Per-stage vertex counts, one line per zoom change. The panel has a hard
    // ceiling - ImGui indexes with 16 bits, so 65535 vertices is all the frame
    // can hold and the game's renderer cannot be told to lift it (it ignores
    // ImDrawCmd::VtxOffset; see beginFrame) - and the only way to keep the map
    // under that ceiling is to know which stage spends the budget. Logged on
    // zoom change rather than per frame so the log stays readable.
    const auto view = basemapResources().view();
    static BasemapStage lastStage = BasemapStage::Idle;
    const bool traceStages = g_state.metresPerPixel != g_loggedStageMpp || view.stage != lastStage;
    lastStage = view.stage;
    g_loggedStageMpp = g_state.metresPerPixel;

    drawBasemap(painter, panel, centreX, centreY, g_state.metresPerPixel, view);
    const int vtxBasemap = traceStages ? painter.drawListStats().vertices : 0;

    drawTrail(painter, panel, player, trail, centreX, centreY, g_state.metresPerPixel, cfg);
    const int vtxTrail = traceStages ? painter.drawListStats().vertices : 0;

    if (view.asset) {
        drawWikiPoints(painter, panel, centreX, centreY, g_state.metresPerPixel, cfg, *view.asset);
    }
    const int vtxWiki = traceStages ? painter.drawListStats().vertices : 0;

    drawUserMarks(painter, panel, centreX, centreY, g_state.metresPerPixel, cfg);
    drawPlayer(painter, panel, player, centreX, centreY, g_state.metresPerPixel, cfg);
    const int vtxMarks = traceStages ? painter.drawListStats().vertices : 0;

    painter.rect(panel.x0, panel.y0, panel.x1, panel.y1, cfg.colBorder, 2.0f * panel.scale);
    drawStatus(painter, panel, player, centreX, centreY, g_state.metresPerPixel, cfg);
    drawBearing(painter, panel, player, markers, cfg);
    drawMarkList(painter, panel, cfg);

    if (traceStages) {
        const int total = painter.drawListStats().vertices;
        SN2MM_INFO("big map vtx: basemap %d (+%d), trail (+%d), wiki (+%d), marks/player (+%d), "
                   "status/bearing (+%d), total %d / 65535",
                   vtxBasemap, vtxBasemap, vtxTrail - vtxBasemap, vtxWiki - vtxTrail,
                   vtxMarks - vtxWiki, total - vtxMarks, total);
    }
}

bool bigMapPanelRect(const Painter& painter, float* outX0, float* outY0, float* outX1,
                     float* outY1) {
    if (!g_state.open) {
        return false;
    }
    const Panel panel = panelFor(painter);
    *outX0 = panel.x0;
    *outY0 = panel.y0;
    *outX1 = panel.x1;
    *outY1 = panel.y1;
    return true;
}

void bigMapScreenToWorld(double screenX, double screenY, double* outX, double* outY) {
    // The caller has to ask for a centre first: this uses the state's own, which
    // resolveCentre() keeps in step with the frame that was just drawn.
    const Panel panel = panelFromState();
    screenToWorldImpl(static_cast<float>(screenX), static_cast<float>(screenY), g_state.centreX,
                      g_state.centreY, g_state.metresPerPixel, panel, outX, outY);
}

void bigMapWorldToScreen(double xCm, double yCm, float* outX, float* outY) {
    const Panel panel = panelFromState();
    worldToScreenImpl(xCm, yCm, g_state.centreX, g_state.centreY, g_state.metresPerPixel, panel,
                      outX, outY);
}

void bigMapCentre(double* outX, double* outY) {
    if (outX != nullptr) *outX = g_state.centreX;
    if (outY != nullptr) *outY = g_state.centreY;
}

// Edge-triggered press, the same contract as settings.cpp's own copy:
// GetAsyncKeyState's low bit means "pressed since the last call". Duplicated
// rather than shared because the two files poll different key sets and sharing it
// would mean a new header for four lines.
bool markKeyPressed(int vk) {
    return (GetAsyncKeyState(vk) & 0x0001) != 0;
}

// The mark keys are only polled while the map is open, so every press made while
// it was closed stays latched in the low bit until the next poll. The first frame
// after opening would then act on all of them at once: a Delete pressed minutes
// ago would erase the mark the same frame's click just created. Draining the bits
// on open is what makes "closed" mean "not listening" rather than "queueing".
//
// R and F are checked without their key-up state because a latched bit survives
// any number of releases; the poll is the only thing that clears it.
void drainMarkKeys() {
    static const int kKeys[] = {VK_ESCAPE, VK_DELETE, 'R', 'F', 'L'};
    for (int vk : kKeys) {
        GetAsyncKeyState(vk);
    }
}

// The nearest mark within the configured radius of a screen point, or -1.
//
// The radius is in pixels, not metres: a mark is picked by putting the cursor on
// it, and how many metres that is depends on the zoom. Comparing in screen space
// is also the only version that stays correct if the panel is resized.
int pickMark(const Panel& panel, float screenX, float screenY, double metresPerPixel,
             float hitPx) {
    const UserMarkStore& store = userMarks();
    if (store.count() <= 0) {
        return -1;
    }
    float bestDistance = hitPx * hitPx;
    int best = -1;
    for (int i = 0; i < store.count(); ++i) {
        const UserMark& mark = store.at(i);
        float sx = 0.0f;
        float sy = 0.0f;
        worldToScreenImpl(mark.xCm, mark.yCm, g_state.centreX, g_state.centreY, metresPerPixel,
                          panel, &sx, &sy);
        const float dx = sx - screenX;
        const float dy = sy - screenY;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= bestDistance) {
            bestDistance = d2;
            best = i;
        }
    }
    return best;
}

int bigMapClick(Painter& painter, const PlayerState& player, float screenX, float screenY) {
    (void)player;
    if (!g_state.open || !painter.ready()) {
        return -1;
    }
    // panelFor(), not panelFromState(): this runs before bigMapDraw on the frame
    // the window is resized, and the state's copy is last frame's.
    const Panel panel = panelFor(painter);
    if (screenX < panel.x0 || screenX > panel.x1 || screenY < panel.y0 ||
        screenY > panel.y1) {
        return -1;
    }

    const Config& cfg = settings();
    const int picked =
        pickMark(panel, screenX, screenY, g_state.metresPerPixel, cfg.bigMapMarkHitPx * panel.scale);
    if (picked >= 0) {
        g_state.selected = picked;
        SN2MM_INFO("marks: selected #%d", picked);
        return picked;
    }

    // Nothing under the cursor, so the click drops a new mark. The depth is taken
    // from the player rather than the terrain: this map has no elevation, and a
    // mark that stored a made-up Z would put a wrong number in the file forever.
    double xCm = 0.0;
    double yCm = 0.0;
    screenToWorldImpl(screenX, screenY, g_state.centreX, g_state.centreY,
                      g_state.metresPerPixel, panel, &xCm, &yCm);
    const double zCm = player.valid ? player.location.Z : 0.0;
    const int added = userMarks().add(xCm, yCm, zCm);
    g_state.selected = added;
    return added;
}

bool bigMapConsumeClick(Painter& painter, const PlayerState& player) {
    if (!g_state.clickPending) {
        return false;
    }
    const float x = g_state.clickX;
    const float y = g_state.clickY;
    const bool fromList = g_state.clickFromList;
    g_state.clickPending = false;
    g_state.clickFromList = false;
    if (!painter.ready() || !g_state.open) {
        return true;
    }
    const Panel panel = panelFor(painter);
    if (g_state.markListOpen && (fromList || markListContains(markListLayout(panel), x, y))) {
        markListClick(panel, x, y);
        return true;
    }
    bigMapClick(painter, player, x, y);
    return true;
}

bool bigMapMarkKeys() {
    if (!g_state.open) {
        return false;
    }
    // Escape and Delete are checked even with no selection so they can be
    // swallowed rather than leaking to the game, which binds both.
    const bool haveSelection =
        g_state.selected >= 0 && g_state.selected < userMarks().count();

    if (markKeyPressed('L')) {
        g_state.markListOpen = !g_state.markListOpen;
        if (g_state.markListOpen) {
            g_state.markListScroll = 0;
            SN2MM_INFO("marks: list opened (%d marks)", userMarks().count());
        } else {
            g_state.markListClearUntil = 0;
            SN2MM_INFO("marks: list closed");
        }
        return true;
    }
    if (markKeyPressed(VK_ESCAPE)) {
        // Escape only ever drops the selection. It deliberately does not close the
        // map: M is the key that opened it, and a second binding for the same
        // action makes "which one did I press" a guess. This is also why it is
        // swallowed here - the game binds Escape to its own pause menu, and a
        // keypress spent clearing a mark should not also open that.
        if (haveSelection || g_state.markListOpen) {
            g_state.selected = -1;
            g_state.markListOpen = false;
            g_state.markListClearUntil = 0;
            SN2MM_INFO("marks: selection cleared");
        }
        return true;
    }
    if (!haveSelection) {
        return false;
    }

    if (markKeyPressed('R')) {
        const UserMark& mark = userMarks().at(g_state.selected);
        const int next = (mark.label + 1) % kUserMarkLabelCount;
        userMarks().setLabel(g_state.selected, next);
        SN2MM_INFO("marks: #%d is now \"%s\"", g_state.selected, kUserMarkLabel[next]);
        return true;
    }
    if (markKeyPressed('F')) {
        const UserMark& mark = userMarks().at(g_state.selected);
        const int next = (mark.colour + 1) % kUserMarkColourCount;
        userMarks().setColour(g_state.selected, next);
        SN2MM_INFO("marks: #%d colour -> index %d", g_state.selected, next);
        return true;
    }
    if (markKeyPressed(VK_DELETE)) {
        const int removed = g_state.selected;
        userMarks().remove(removed);
        // Everything after the hole shifts down by one, so the selection would
        // point at the wrong mark; dropping it is the only honest option.
        g_state.selected = -1;
        SN2MM_INFO("marks: #%d removed", removed);
        return true;
    }
    return false;
}

}  // namespace sn2mm
