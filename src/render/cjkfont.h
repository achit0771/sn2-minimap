// cjkfont.h - CJK glyphs, rasterised at run time instead of baked.
//
// The game's ImGui atlas is latin-only: it was measured against the shipped
// build and every Chinese character came out as the fallback '?'. Adding a font
// to that atlas was tried and rejected - the ImGuiIO the loader hands us has a
// null FontDefault and backendFlags 0, so it is not the context the game draws
// with, and poking the atlas through it takes the process down.
//
// So the glyphs come from somewhere else entirely: GDI. Windows already has a
// CJK face installed (Microsoft YaHei), GetGlyphOutlineW hands back a 1bpp
// bitmap, and the painter already knows how to fill a rectangle. Nothing here
// touches the game's fonts, its textures, or its memory.
//
// Why run time rather than a baked atlas: the text this mod shows is not fixed
// - save names, marker labels and the numbers in every readout are all dynamic.
// A baked set would have to be re-baked for every new string, and a missing
// glyph would draw as nothing. Rasterising on demand costs one GDI call per
// distinct (character, size) pair, once, and then it is a cache hit forever.
//
// The one thing this cannot do is draw antialiased edges: GGO_BITMAP is
// bilevel, which is exactly what a rectangle-per-run painter wants, and at the
// sizes used here (13-20 px) it reads cleanly on the dark panels.
#pragma once

#include <cstdint>

namespace sn2mm {

// One rasterised character. Rows are packed 1bpp, most significant bit first,
// each row padded out to a 4-byte boundary - the layout GetGlyphOutlineW uses,
// kept as-is so the copy out of GDI is a memcpy and not a re-pack.
struct CjkGlyph {
    int width = 0;       // black box width in pixels
    int height = 0;      // black box height in pixels
    int originX = 0;     // left edge, relative to the pen position
    int originY = 0;     // top edge, relative to the baseline (up is positive)
    int advance = 0;     // pen movement after this glyph
    int stride = 0;      // bytes per row in bits
    const uint8_t* bits = nullptr;  // owned by the cache, valid until shutdown
};

// Measures a UTF-8 string at pixelSize without drawing it. Returns 0 for an
// empty or undecodable string. The first call for a size creates the GDI font,
// so it is not free; subsequent calls only walk the cache.
float cjkTextWidth(const char* utf8, float pixelSize);

// Height of the font box at pixelSize, i.e. what a single line of text
// occupies vertically. Used for line spacing where a line may mix scripts.
float cjkLineHeight(float pixelSize);

// Walks a UTF-8 string and hands every glyph to the sink, in order, already
// positioned. The callback receives the glyph and the absolute top-left of its
// black box, so the caller only has to turn set bits into rectangles.
//
// A callback rather than returning a vector: the draw path is per-frame and
// allocating a list of a few hundred glyphs 60 times a second is exactly the
// kind of garbage that shows up as a stutter in a game.
using CjkGlyphSink = void (*)(void* user, const CjkGlyph& glyph, float x, float y);
void cjkWalkGlyphs(const char* utf8, float pixelSize, float originX, float originY,
                   CjkGlyphSink sink, void* user);

// Drops every cached glyph and the GDI objects behind them. Called when the
// game shuts down; not needed in normal operation, since the cache is bounded
// by (distinct characters x distinct sizes) and that is a few hundred entries.
void cjkFontShutdown();

}  // namespace sn2mm
