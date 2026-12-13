// cjkfont.cpp - GDI-backed CJK rasteriser, with a cache.
//
// The whole file is one idea: a character at a size is a pure function of those
// two inputs, so compute it once and keep the bits. Everything else here is
// bookkeeping around that - UTF-8 decoding, the GDI dance to get a bitmap out,
// and a lock so the render thread and the game thread cannot race on the cache.
//
// GDI specifics that matter:
//
//   * GetGlyphOutlineW with GGO_BITMAP returns a packed 1bpp bitmap whose rows
//     are DWORD-aligned, and a GLYPHMETRICS giving the black box size and its
//     offset from the pen. originY is measured *up* from the baseline, so the
//     top of the box on screen is baseline - originY - height.
//   * The bitmap is inverted relative to what you want: bit set = ink.
//   * ANTIALIASED_QUALITY would give a grey ramp, but GGO_BITMAP ignores it and
//     always returns bilevel. That is fine here; the painter fills rectangles.
#include "render/cjkfont.h"

#include <windows.h>

#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace sn2mm {

namespace {

// Fonts are created at the integer pixel sizes actually asked for, so the
// cache key is (codepoint << 8) | size. Sizes are clamped into 8..64: below 8
// a CJK glyph is an unreadable blob, above 64 nobody is reading a map label.
constexpr int kMinSize = 8;
constexpr int kMaxSize = 64;

std::mutex g_mutex;
std::unordered_map<uint32_t, CjkGlyph> g_glyphs;
// Bitmap storage, kept alive because CjkGlyph::bits points into it. A deque
// would do; a vector of vectors is simpler and never moves a buffer it has
// already handed out - reserve() on the outer vector is what guarantees that.
std::vector<std::vector<uint8_t>> g_bits;
std::unordered_map<int, HFONT> g_fonts;

// Which installed face to use. YaHei ships with every Windows since Vista and
// is the one a Chinese reader expects; the fallbacks are for stripped-down
// installs that dropped it.
const wchar_t* const kFaceCandidates[] = {
    L"Microsoft YaHei",
    L"Microsoft YaHei UI",
    L"SimHei",
    L"SimSun",
    L"Segoe UI",
};

// Decodes one UTF-8 codepoint and advances `p`. Returns 0 at the end or on a
// malformed sequence (one byte skipped, so a bad string cannot loop forever).
uint32_t nextCodepoint(const char*& p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == 0) {
        return 0;
    }
    if (c < 0x80) {
        ++p;
        return c;
    }
    int extra = 0;
    uint32_t cp = 0;
    if ((c & 0xE0) == 0xC0) {
        extra = 1;
        cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        extra = 2;
        cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        extra = 3;
        cp = c & 0x07;
    } else {
        ++p;
        return 0;
    }
    ++p;
    for (int i = 0; i < extra; ++i) {
        const unsigned char cc = static_cast<unsigned char>(*p);
        if ((cc & 0xC0) != 0x80) {
            return 0;
        }
        cp = (cp << 6) | (cc & 0x3F);
        ++p;
    }
    return cp;
}

HFONT fontFor(int size) {
    const auto it = g_fonts.find(size);
    if (it != g_fonts.end()) {
        return it->second;
    }
    HFONT font = nullptr;
    for (const wchar_t* face : kFaceCandidates) {
        font = CreateFontW(-size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                           DEFAULT_PITCH | FF_DONTCARE, face);
        if (font != nullptr) {
            break;
        }
    }
    g_fonts[size] = font;
    return font;
}

// Rasterises one codepoint. Returns a zeroed glyph when GDI has nothing for it,
// which the caller treats as a space: a missing glyph must not shift the rest
// of the line, or the whole readout slides.
CjkGlyph rasterise(uint32_t cp, int size) {
    CjkGlyph out;
    HFONT font = fontFor(size);
    if (font == nullptr) {
        return out;
    }
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) {
        return out;
    }
    const HGDIOBJ old = SelectObject(dc, font);

    MAT2 mat{};
    mat.eM11.value = 1;
    mat.eM22.value = 1;
    GLYPHMETRICS gm{};
    const DWORD need = GetGlyphOutlineW(dc, cp, GGO_BITMAP, &gm, 0, nullptr, &mat);
    if (need == GDI_ERROR || need == 0) {
        SelectObject(dc, old);
        DeleteDC(dc);
        return out;
    }

    std::vector<uint8_t> buf(need, 0);
    if (GetGlyphOutlineW(dc, cp, GGO_BITMAP, &gm, need, buf.data(), &mat) == GDI_ERROR) {
        SelectObject(dc, old);
        DeleteDC(dc);
        return out;
    }
    SelectObject(dc, old);
    DeleteDC(dc);

    out.width = static_cast<int>(gm.gmBlackBoxX);
    out.height = static_cast<int>(gm.gmBlackBoxY);
    out.originX = static_cast<int>(gm.gmptGlyphOrigin.x);
    out.originY = static_cast<int>(gm.gmptGlyphOrigin.y);
    out.advance = static_cast<int>(gm.gmCellIncX);
    if (out.width <= 0 || out.height <= 0) {
        return out;
    }
    // Rows are DWORD-aligned in the GDI buffer; that is also what the draw side
    // indexes with, so it is kept rather than re-packed.
    out.stride = ((out.width + 31) / 32) * 4;
    g_bits.emplace_back(std::move(buf));
    out.bits = g_bits.back().data();
    return out;
}

const CjkGlyph& glyphFor(uint32_t cp, int size) {
    const uint32_t key = (cp << 8) | static_cast<uint32_t>(size);
    const auto it = g_glyphs.find(key);
    if (it != g_glyphs.end()) {
        return it->second;
    }
    return g_glyphs.emplace(key, rasterise(cp, size)).first->second;
}

int clampSize(float pixelSize) {
    int size = static_cast<int>(std::lround(pixelSize));
    if (size < kMinSize) {
        size = kMinSize;
    }
    if (size > kMaxSize) {
        size = kMaxSize;
    }
    return size;
}

}  // namespace

float cjkTextWidth(const char* utf8, float pixelSize) {
    if (utf8 == nullptr || *utf8 == '\0') {
        return 0.0f;
    }
    const int size = clampSize(pixelSize);
    std::lock_guard<std::mutex> lock(g_mutex);
    float x = 0.0f;
    const char* p = utf8;
    while (true) {
        const uint32_t cp = nextCodepoint(p);
        if (cp == 0) {
            break;
        }
        const CjkGlyph& g = glyphFor(cp, size);
        x += static_cast<float>(g.advance != 0 ? g.advance : size / 2);
    }
    return x;
}

float cjkLineHeight(float pixelSize) {
    return static_cast<float>(clampSize(pixelSize));
}

void cjkWalkGlyphs(const char* utf8, float pixelSize, float originX, float originY,
                   CjkGlyphSink sink, void* user) {
    if (utf8 == nullptr || *utf8 == '\0' || sink == nullptr) {
        return;
    }
    const int size = clampSize(pixelSize);
    std::lock_guard<std::mutex> lock(g_mutex);
    // originY is the top of the line box; GDI measures from the baseline, which
    // sits one ascent down. Deriving it from the size keeps a mixed line (Chinese
    // next to ASCII) on one baseline without needing a second font metric call.
    const float baseline = originY + static_cast<float>(size) * 0.82f;
    float penX = originX;
    const char* p = utf8;
    while (true) {
        const uint32_t cp = nextCodepoint(p);
        if (cp == 0) {
            break;
        }
        const CjkGlyph& g = glyphFor(cp, size);
        if (g.width > 0 && g.height > 0) {
            const float gx = penX + static_cast<float>(g.originX);
            const float gy = baseline - static_cast<float>(g.originY);
            sink(user, g, gx, gy);
        }
        penX += static_cast<float>(g.advance != 0 ? g.advance : size / 2);
    }
}

void cjkFontShutdown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& entry : g_fonts) {
        if (entry.second != nullptr) {
            DeleteObject(entry.second);
        }
    }
    g_fonts.clear();
    g_glyphs.clear();
    g_bits.clear();
}

}  // namespace sn2mm
