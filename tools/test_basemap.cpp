// test_basemap.cpp - guards the 2D greedy merge the basemap is painted with.
//
// Written after the column-major merge blew ImGui's 16-bit index budget and the
// fullscreen map stopped dead halfway down the screen (NOTES.md, "The basemap
// ran out of indices"). A screenshot shows that as "the bottom half is black",
// which is indistinguishable from a broken sampler, so the properties that
// separate the two live here instead:
//
//   * every on-map cell is covered exactly once - no gap (sampler bug) and no
//     double cover (overdraw that also inflates the count);
//   * no rectangle contains two different palette indices;
//   * off-map cells are covered by nothing at all;
//   * the returned count is the true count even when the output array is too
//     small, because that is how the caller learns to retry coarser instead of
//     drawing a partial map.
#include <cstdio>
#include <cstring>
#include <vector>

#include "ui/basemap.h"

namespace {

using sn2mm::MapRect;

int g_failures = 0;

void fail(const char* what) {
    std::printf("FAIL %s\n", what);
    ++g_failures;
}

// Rebuilds the grid from the rectangles and compares it cell by cell. This is
// the check that catches both failure modes at once: a hole shows as "not
// covered", an overlap as "covered twice".
void checkCoverage(const char* what, const std::vector<int16_t>& grid, int cols, int rows,
                   const std::vector<MapRect>& rects, int count) {
    std::vector<int> seen(static_cast<size_t>(cols) * rows, 0);
    for (int i = 0; i < count; ++i) {
        const MapRect& r = rects[static_cast<size_t>(i)];
        if (r.w <= 0 || r.h <= 0) {
            fail(what);
            std::printf("     rectangle %d is empty (%d,%d %dx%d)\n", i, r.x, r.y, r.w, r.h);
            continue;
        }
        if (r.x < 0 || r.y < 0 || r.x + r.w > cols || r.y + r.h > rows) {
            fail(what);
            std::printf("     rectangle %d out of range (%d,%d %dx%d)\n", i, r.x, r.y, r.w, r.h);
            continue;
        }
        for (int y = r.y; y < r.y + r.h; ++y) {
            for (int x = r.x; x < r.x + r.w; ++x) {
                const size_t at = static_cast<size_t>(y) * cols + x;
                ++seen[at];
                if (grid[at] != r.index) {
                    fail(what);
                    std::printf("     rectangle %d covers (%d,%d) index %d, grid says %d\n", i, x, y,
                                r.index, static_cast<int>(grid[at]));
                }
            }
        }
    }

    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            const size_t at = static_cast<size_t>(y) * cols + x;
            const int want = grid[at] < 0 ? 0 : 1;
            if (seen[at] != want) {
                fail(what);
                std::printf("     cell (%d,%d) index %d covered %d time(s), want %d\n", x, y,
                            static_cast<int>(grid[at]), seen[at], want);
                return;
            }
        }
    }
}

void run(const char* what, std::vector<int16_t> grid, int cols, int rows, int expectCount) {
    std::vector<unsigned char> marks(static_cast<size_t>(cols) * rows, 0);
    std::vector<MapRect> rects(static_cast<size_t>(cols) * rows + 1);
    const int count =
        sn2mm::mergeRects(grid.data(), cols, rows, marks.data(), rects.data(),
                          static_cast<int>(rects.size()));
    if (count != expectCount) {
        std::printf("FAIL %s: %d rectangles, want %d\n", what, count, expectCount);
        ++g_failures;
    }
    checkCoverage(what, grid, cols, rows, rects, count);
}

}  // namespace

int main() {
    // One colour everywhere: a single rectangle, which is the whole point of
    // merging - 64 cells must not become 64 rectangles.
    run("uniform 8x8", std::vector<int16_t>(64, 3), 8, 8, 1);

    // Nothing on the map: no rectangles, and no coverage.
    run("all off-map", std::vector<int16_t>(64, -1), 8, 8, 0);

    // Two colours split down the middle: two rectangles, not sixteen.
    {
        std::vector<int16_t> grid(8 * 8, 0);
        for (int y = 0; y < 8; ++y) {
            for (int x = 4; x < 8; ++x) {
                grid[static_cast<size_t>(y) * 8 + x] = 1;
            }
        }
        run("vertical split", grid, 8, 8, 2);
    }

    // Checkerboard: the worst case, and the reason a budget is needed at all.
    {
        std::vector<int16_t> grid(64);
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                grid[static_cast<size_t>(y) * 8 + x] = static_cast<int16_t>((x + y) & 1);
            }
        }
        run("checkerboard", grid, 8, 8, 64);
    }

    // A hole in the middle of one colour must not be covered, and must not stop
    // the merge from joining around it more than necessary.
    {
        std::vector<int16_t> grid(64, 5);
        grid[static_cast<size_t>(3) * 8 + 3] = -1;
        run("single hole", grid, 8, 8, 4);
    }

    // A thin diagonal line of one colour over another: the coastline case, where
    // a 2D merge has to give up early and fall back to single cells along it.
    {
        std::vector<int16_t> grid(64, 0);
        for (int i = 0; i < 8; ++i) {
            grid[static_cast<size_t>(i) * 8 + i] = 1;
        }
        run("diagonal", grid, 8, 8, 22);
    }

    // Truncation: the caller must still learn the true count.
    {
        const int cols = 8;
        const int rows = 8;
        std::vector<int16_t> grid(64);
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < cols; ++x) {
                grid[static_cast<size_t>(y) * cols + x] = static_cast<int16_t>((x + y) & 1);
            }
        }
        std::vector<unsigned char> marks(64, 0);
        std::vector<MapRect> rects(4);
        const int count = sn2mm::mergeRects(grid.data(), cols, rows, marks.data(), rects.data(), 4);
        if (count != 64) {
            std::printf("FAIL truncation: count %d, want 64\n", count);
            ++g_failures;
        }
        // And the four it did keep must be valid, non-overlapping rectangles.
        std::vector<int> seen(64, 0);
        for (int i = 0; i < 4; ++i) {
            for (int y = rects[i].y; y < rects[i].y + rects[i].h; ++y) {
                for (int x = rects[i].x; x < rects[i].x + rects[i].w; ++x) {
                    ++seen[static_cast<size_t>(y) * cols + x];
                }
            }
        }
        for (int i = 0; i < 64; ++i) {
            if (seen[static_cast<size_t>(i)] > 1) {
                std::printf("FAIL truncation: cell %d written twice\n", i);
                ++g_failures;
                break;
            }
        }
    }

    // Degenerate sizes: never read past the end, never divide by zero.
    {
        std::vector<unsigned char> marks(1, 0);
        std::vector<MapRect> rects(1);
        if (sn2mm::mergeRects(nullptr, 0, 0, marks.data(), rects.data(), 1) != 0) {
            fail("zero size");
        }
        std::vector<int16_t> one{7};
        if (sn2mm::mergeRects(one.data(), 1, 1, marks.data(), rects.data(), 1) != 1) {
            fail("one cell");
        }
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all basemap merge checks passed\n");
    return 0;
}
