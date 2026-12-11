// basemap.h - block grid -> rectangles, by 2D greedy merging.
//
// The fullscreen map paints the baked wiki raster as rectangles, one per region
// of equal palette index, because the draw path has no texture API. The first
// version merged runs down each screen column; on this data that produced 83694
// vertices for one panel, and ImGui's 16-bit index buffer gives out at 65535 -
// the map stopped dead halfway down the screen. Merging in two dimensions (run
// right, then extend that whole run downward) measured 2400..8200 rectangles at
// the block sizes this map uses, which fits with room to spare.
//
// Header-only and free of ImGui so the merge can be tested on a synthetic grid:
// the properties that matter (every cell covered exactly once, no rectangle
// spanning two colours, a bounded rectangle count) are all checkable without the
// game running. See tools/test_basemap.cpp.
#pragma once

#include <cstdint>
#include <cstring>

namespace sn2mm {

// One merged rectangle, in block cells rather than pixels: the caller owns the
// block size and converts. `index` is the palette index every cell in it shares.
struct MapRect {
    int x;
    int y;
    int w;
    int h;
    int index;
};

// Merges `grid` (row-major, cols x rows, negative = draw nothing) into
// rectangles, writing them to `out`.
//
// `marks` must hold cols*rows bytes and is scratch; it is cleared here.
//
// Returns the number of rectangles the grid actually needs, which may exceed
// `maxRects` - in that case only the first maxRects were written, and the caller
// is expected to treat the count as "over budget" and retry with a coarser grid
// rather than drawing a partial map. That is the whole point of returning the
// true count: a truncated rectangle list is the failure mode this replaced.
inline int mergeRects(const int16_t* grid, int cols, int rows, unsigned char* marks, MapRect* out,
                      int maxRects) {
    if (cols <= 0 || rows <= 0) {
        return 0;
    }
    std::memset(marks, 0, static_cast<size_t>(cols) * static_cast<size_t>(rows));

    int count = 0;
    for (int y = 0; y < rows; ++y) {
        const int rowBase = y * cols;
        for (int x = 0; x < cols; ++x) {
            const int i = rowBase + x;
            if (marks[i]) {
                continue;
            }
            const int16_t index = grid[i];
            if (index < 0) {
                // Off the map: no rectangle, and marked so the greedy width
                // search below never straddles it.
                marks[i] = 1;
                continue;
            }

            int w = 1;
            while (x + w < cols && !marks[i + w] && grid[i + w] == index) {
                ++w;
            }

            int h = 1;
            for (;;) {
                const int next = (y + h) * cols + x;
                if (y + h >= rows) {
                    break;
                }
                bool rowMatches = true;
                for (int k = 0; k < w; ++k) {
                    if (marks[next + k] || grid[next + k] != index) {
                        rowMatches = false;
                        break;
                    }
                }
                if (!rowMatches) {
                    break;
                }
                ++h;
            }

            for (int yy = y; yy < y + h; ++yy) {
                const int base = yy * cols + x;
                for (int k = 0; k < w; ++k) {
                    marks[base + k] = 1;
                }
            }

            if (count < maxRects) {
                out[count] = MapRect{x, y, w, h, index};
            }
            ++count;
        }
    }
    return count;
}

}  // namespace sn2mm
