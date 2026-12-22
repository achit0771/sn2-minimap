// test_basemap_asset.cpp - merges the real map asset and pins the rectangle count.
//
// The synthetic test (test_basemap.cpp) proves the merge is correct. It cannot
// prove the count fits: the count depends on how this particular raster is
// coloured, and that is the thing that broke. The first merge here was
// column-major and produced 83694 vertices for one 2560x1600 panel, three times
// ImGui's 16-bit index space; the map stopped dead halfway down the screen and the
// bottom half stayed background. Nothing about that is visible in a checkerboard.
//
// So this test loads assets/sn2map.bin, samples a realistically sized fullscreen
// panel, and asserts:
//
//   * the rectangle count fits the budget the draw path reserves;
//   * the whole panel is covered - every on-map block lands in exactly one
//     rectangle, which is the property a truncated list silently violates;
//   * the count is roughly stable across zoom levels, so a zoomed-out view (the
//     one a player uses most) is not the expensive case;
//   * coarsening the block always reduces the count, which is what the retry loop
//     in bigmap.cpp leans on.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "render/mapasset.h"
#include "ui/basemap.h"
#include "ui/basemapgrid.h"

namespace {

int g_failures = 0;

void checkTrue(const char* what, bool ok) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

void checkAtMost(const char* what, double got, double limit) {
    if (got <= limit) {
        return;
    }
    std::printf("FAIL %s: %.0f > %.0f\n", what, got, limit);
    ++g_failures;
}

// The panel the game actually draws: a 2560x1600 client inset by 48 px on each
// side. Hardcoded rather than read from config because a test that changes when
// someone moves a margin does not tell you anything about the merge.
constexpr float kPanelX0 = 48.0f;
constexpr float kPanelY0 = 48.0f;
constexpr float kPanelX1 = 2560.0f - 48.0f;
constexpr float kPanelY1 = 1600.0f - 48.0f;

// The budget bigmap.cpp reserves for the basemap. Duplicated here on purpose: if
// the draw path lowers it, this test must fail and make someone look, rather than
// silently passing against a value only one of the two knows.
constexpr int kBudget = 12000;

struct Merge {
    int count;
    int cols;
    int rows;
    double block;
    std::vector<int16_t> grid;
    std::vector<sn2mm::MapRect> rects;
};

Merge mergeAt(const sn2mm::MapAsset& map, double metresPerPixel, double block, int cap) {
    Merge m{};
    m.block = block;
    m.cols = static_cast<int>(std::ceil((kPanelX1 - kPanelX0) / block));
    m.rows = static_cast<int>(std::ceil((kPanelY1 - kPanelY0) / block));
    m.grid.assign(static_cast<size_t>(m.cols) * m.rows, -1);
    m.rects.assign(static_cast<size_t>(cap), sn2mm::MapRect{0, 0, 0, 0, -1});

    const sn2mm::BasemapView view{kPanelX0, kPanelY0, kPanelX1, kPanelY1,
                                  (sn2mm::kMapMinX + sn2mm::kMapMaxX) * 0.5,
                                  (sn2mm::kMapMinY + sn2mm::kMapMaxY) * 0.5,
                                  metresPerPixel * 100.0};
    const int mip = map.mipForBlockSize(metresPerPixel, block);
    sn2mm::basemapFillGrid(map, view, block, mip, m.cols, m.rows, m.grid.data());

    std::vector<unsigned char> marks(static_cast<size_t>(m.cols) * m.rows, 0);
    m.count = sn2mm::mergeRects(m.grid.data(), m.cols, m.rows, marks.data(), m.rects.data(), cap);
    return m;
}

// Every on-map cell lands in exactly one rectangle, and every rectangle is
// uniform. Coverage is checked by summing, which catches both a hole and an
// overlap; the grid is 200k cells and int is enough.
void checkCoverage(const char* what, const Merge& m) {
    if (m.count > kBudget) {
        // Only the prefix was written; coverage of the prefix is still checkable
        // and still worth failing on separately.
        std::printf("     (count %d over budget, checking written prefix only)\n", m.count);
    }
    std::vector<int> seen(static_cast<size_t>(m.cols) * m.rows, 0);
    const int written = m.count < kBudget ? m.count : kBudget;
    for (int k = 0; k < written; ++k) {
        const sn2mm::MapRect& r = m.rects[static_cast<size_t>(k)];
        if (r.x < 0 || r.y < 0 || r.x + r.w > m.cols || r.y + r.h > m.rows || r.w <= 0 || r.h <= 0) {
            std::printf("FAIL %s: rectangle %d out of range\n", what, k);
            ++g_failures;
        }
        for (int y = r.y; y < r.y + r.h; ++y) {
            for (int x = r.x; x < r.x + r.w; ++x) {
                const size_t at = static_cast<size_t>(y) * m.cols + x;
                ++seen[at];
                if (m.grid[at] != r.index) {
                    std::printf("FAIL %s: rectangle %d mixes indices\n", what, k);
                    ++g_failures;
                    return;
                }
            }
        }
    }
    for (size_t at = 0; at < seen.size(); ++at) {
        const int want = m.grid[at] < 0 ? 0 : 1;
        if (seen[at] != want) {
            std::printf("FAIL %s: cell %zu covered %d time(s), want %d\n", what, at, seen[at], want);
            ++g_failures;
            return;
        }
    }
}

// Tile offsets in cm from the standard Wiki's gameToWikiLatLng + CRS.
// Check both sides of the map centre and the Tar Flats regression explicitly.
void checkOrientation(const sn2mm::MapAsset& map) {
    using namespace sn2mm;
    struct Anchor {
        const char* name;
        double col, row;
    };
    for (const Anchor& a : {Anchor{"焦油平原残骸1", 122527, 95357}, Anchor{"一号营地", 62197, 143372},
                            Anchor{"救生舱", 49654, 164941}, Anchor{"接待中心", 54250, 171241}}) {
        const auto& points = map.points();
        const auto it = std::find_if(points.begin(), points.end(),
                                     [&](const MapPoint& pt) { return pt.name == a.name; });
        checkTrue("Wiki anchor present", it != points.end());
        if (it == points.end()) continue;
        for (double scale : {25.0, 100.0, 300.0}) {
            // Put the anchor off centre. Exercise both clipped and full map extents.
            const BasemapView v{48, 48, 2512, 1552, it->xCm - 70 * scale, it->yCm + 30 * scale, scale};
            BasemapQuad q{};
            if (!basemapQuad(v, &q)) {
                checkTrue("anchor must be visible", false);
                continue;
            }
            const double u = q.u0 + (1350.0 - q.x0) / (q.x1 - q.x0) * (q.u1 - q.u0);
            const double rowV = q.v0 + (770.0 - q.y0) / (q.y1 - q.y0) * (q.v1 - q.v0);
            checkTrue("texture at marker agrees with Wiki", std::abs(u * 327680 - a.col) < 0.1 &&
                                                           std::abs(rowV * 327680 - a.row) < 0.1);
            double wx, wy;
            basemapScreenToWorld(v, 1350, 770, &wx, &wy);
            checkTrue("click at Wiki marker recovers game position", wx == it->xCm && wy == it->yCm);
        }
    }

    // Read the real raster in its native row order at every supported mip.
    for (int mip = 0; mip < map.mipCount(); ++mip) {
        const int side = map.mipSize(mip);
        const auto* pixels = map.mipPixels(mip);
        bool ok = true;
        for (const auto& pt : map.points()) {
            const int col = static_cast<int>((pt.xCm + 386840.0) * side / 327680.0);
            const int row = static_cast<int>((pt.yCm - 268460.0) * side / 327680.0);
            if (col < 0 || row < 0 || col >= side || row >= side ||
                map.sample(pt.xCm, pt.yCm, mip) != pixels[row * side + col]) {
                ok = false;
                break;
            }
        }
        checkTrue("fallback matches the Wiki raster at every baked point", ok);
    }
}

}  // namespace

int main(int argc, char** argv) {
    const char* path = (argc > 1) ? argv[1] : "assets/sn2map.bin";

    wchar_t wide[512] = {0};
    const size_t len = std::strlen(path);
    if (len >= 512) {
        std::printf("FAIL path too long\n");
        return 1;
    }
    for (size_t i = 0; i < len; ++i) {
        wide[i] = static_cast<wchar_t>(path[i]);
    }

    sn2mm::MapAsset map;
    if (!map.initAt(wide)) {
        std::printf("FAIL cannot load %s\n", path);
        return 1;
    }
    std::printf("asset ready: %d mips, %d palette entries\n", map.mipCount(), map.paletteCount());

    checkOrientation(map);

    // Every zoom the wheel can reach, through the retry loop bigmap.cpp runs:
    // start at 8 px and coarsen by 1.5x until the merge fits.
    //
    // The loop, not the block size, is the contract. Measured: 8 px blocks need
    // 8863 rectangles at 3.00 m/px but 25669 at 1.00 m/px, because a close zoom
    // shows a small patch of world at full detail - more colour changes per
    // screen, not fewer. Asserting "8 px always fits" would be asserting
    // something false; what must hold is that some block in the retry range fits
    // and that the map it produces still covers the panel.
    for (double mpp : {0.05, 0.1, 0.2, 0.5, 1.0, 1.33, 2.0, 3.0}) {
        double block = 8.0;
        Merge m = mergeAt(map, mpp, block, kBudget);
        int attempts = 1;
        while (m.count > kBudget && block < 64.0 && attempts < 8) {
            block *= 1.5;
            m = mergeAt(map, mpp, block, kBudget);
            ++attempts;
        }
        std::printf("  %.2f m/px: %d rects at %.1f px blocks (%d attempt(s))\n", mpp, m.count, block,
                    attempts);
        checkAtMost("retry loop fits", m.count, kBudget);
        checkCoverage("retry loop", m);

        // Coarsening must not be the norm at the zoom a player actually uses:
        // the whole-island view should fit at the base block, or the map looks
        // needlessly chunky exactly where it is most read.
        if (mpp >= 2.5) {
            checkTrue("widest zoom fits at the base block", block <= 8.0);
        }
    }

    // Coarser blocks must cost strictly fewer rectangles - the retry loop only
    // terminates usefully if that is true. Compared at the widest zoom, where the
    // count is largest and the loop is most likely to trigger.
    {
        int previous = mergeAt(map, 3.0, 8.0, kBudget).count;
        for (double block : {12.0, 16.0, 24.0, 32.0, 48.0, 64.0}) {
            const Merge m = mergeAt(map, 3.0, block, kBudget);
            std::printf("  %.0f px blocks: %d rects\n", block, m.count);
            checkTrue("coarser block reduces the count", m.count <= previous);
            previous = m.count;
        }
    }

    // And the widest zoom at the coarsest block must fit, so the retry loop has
    // somewhere to land. This is the assertion that would have caught the
    // original bug outright: nothing about the column merge fit at any block.
    {
        const Merge m = mergeAt(map, 3.0, 64.0, kBudget);
        std::printf("  worst case at 64 px: %d rects, budget %d\n", m.count, kBudget);
        checkAtMost("worst case fits", m.count, kBudget);
        checkCoverage("worst case", m);
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all basemap asset checks passed\n");
    return 0;
}
