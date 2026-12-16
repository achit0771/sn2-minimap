#include "render/draw.h"

#include <windows.h>

#include <cmath>

#include "offsets.h"
#include "render/cjkfont.h"
#include "ui/gamewindow.h"
#include "util/log.h"
#include "util/symbols.h"

namespace sn2mm {

namespace {

// Byte offsets into ImDrawList / ImDrawListSharedData, read off the shipped
// binary's ImGui. They are stable for this ImGui version and only ever used to
// borrow the font size for a single AddText call.
constexpr std::ptrdiff_t kDrawListSharedDataOffset = 0x38;
constexpr std::ptrdiff_t kSharedDataFontSizeOffset = 0x20;

// ImDrawList's own buffers (PDB: CmdBuffer +0x00, IdxBuffer +0x10, VtxBuffer
// +0x20, Flags +0x30, _VtxCurrentIdx +0x34). ImVector puts Size first, so the
// counter sits at the start of each buffer.
constexpr std::ptrdiff_t kDrawListCmdBufferSize = 0x00;
constexpr std::ptrdiff_t kDrawListIdxBufferSize = 0x10;
constexpr std::ptrdiff_t kDrawListVtxBufferSize = 0x20;
constexpr std::ptrdiff_t kDrawListFlags = 0x30;
constexpr std::ptrdiff_t kDrawListCurrentIdx = 0x34;

// ImDrawListFlags_AllowVtxOffset == 1 << 3. With this set, PrimReserve closes
// the current command and starts a new one when the 16-bit vertex index would
// overflow; without it, it simply stops emitting geometry. The game's own
// foreground draw list ships with flags 0x7, so the bit is missing and a panel
// over 65535 vertices gets truncated - which is exactly the big map tearing.
constexpr unsigned kDrawListFlagsAllowVtxOffset = 0x8;

// Vertices one draw list can hold. ImGui indexes with 16 bits, so this is a
// property of the format, not a tunable. Nothing inside the mod can raise it:
// splitting the batch would need the renderer to honour ImDrawCmd::VtxOffset,
// and this game's renderer does not (see beginFrame).
constexpr int kMaxFrameVertices = 65535;

template <typename T>
T resolve(uintptr_t base, uintptr_t rva, const char* name, const char* loaderName) {
    T fn = reinterpret_cast<T>(symbolAddress(base, rva, loaderName));
    if (fn == nullptr) {
        SN2MM_ERROR("failed to resolve %s (rva 0x%llX)", name,
                    static_cast<unsigned long long>(rva));
    }
    return fn;
}

}  // namespace

bool Painter::init(uintptr_t moduleBase) {
    getForegroundDrawList_ = resolve<FnGetForegroundDrawList>(
        moduleBase, rva::RVA_ImGui_GetForegroundDrawList, "ImGui::GetForegroundDrawList",
        "ImGui::GetForegroundDrawList");
    getIO_ = resolve<FnGetIO>(moduleBase, rva::RVA_ImGui_GetIO, "ImGui::GetIO", "ImGui::GetIO");
    addLine_ = resolve<FnAddLine>(moduleBase, rva::RVA_ImDrawList_AddLine, "AddLine",
                                  "ImDrawList::AddLine");
    addCircle_ = resolve<FnAddCircle>(moduleBase, rva::RVA_ImDrawList_AddCircle, "AddCircle",
                                      "ImDrawList::AddCircle");
    addCircleFilled_ = resolve<FnAddCircleFilled>(moduleBase, rva::RVA_ImDrawList_AddCircleFilled,
                                                  "AddCircleFilled", "ImDrawList::AddCircleFilled");
    addRect_ = resolve<FnAddRect>(moduleBase, rva::RVA_ImDrawList_AddRect, "AddRect",
                                  "ImDrawList::AddRect");
    addRectFilled_ = resolve<FnAddRectFilled>(moduleBase, rva::RVA_ImDrawList_AddRectFilled,
                                              "AddRectFilled", "ImDrawList::AddRectFilled");
    addTriangleFilled_ =
        resolve<FnAddTriangleFilled>(moduleBase, rva::RVA_ImDrawList_AddTriangleFilled,
                                     "AddTriangleFilled", "ImDrawList::AddTriangleFilled");
    addPolyline_ = resolve<FnAddPolyline>(moduleBase, rva::RVA_ImDrawList_AddPolyline, "AddPolyline",
                                          "ImDrawList::AddPolyline");
    addConvexPolyFilled_ =
        resolve<FnAddConvexPolyFilled>(moduleBase, rva::RVA_ImDrawList_AddConvexPolyFilled,
                                       "AddConvexPolyFilled", "ImDrawList::AddConvexPolyFilled");
    addText_ = resolve<FnAddText>(moduleBase, rva::RVA_ImDrawList_AddText, "AddText",
                                  "ImDrawList::AddText");
    // CalcTextSize is the one ImGui call the loader has no symbol for: it is
    // used to centre the readout, so it stayed out of the loader's table.
    calcTextSize_ = resolve<FnCalcTextSize>(moduleBase, rva::RVA_ImGui_CalcTextSize, "CalcTextSize",
                                            nullptr);
    pathArcTo_ = resolve<FnPathArcTo>(moduleBase, rva::RVA_ImDrawList_PathArcTo, "PathArcTo",
                                      "ImDrawList::PathArcTo");
    // Resolved by RVA only: the loader's table predates this entry, and the
    // caller has a fallback anyway (allowVtxOffset makes ImGui split the batch
    // on its own), so a miss here degrades rather than disables the painter.
    addDrawCmd_ = resolve<FnAddDrawCmd>(moduleBase, rva::RVA_ImDrawList_AddDrawCmd, "AddDrawCmd",
                                        nullptr);
    // Not part of the required set: without it the basemap falls back to
    // rectangles, which is the state the mod shipped in until now.
    addImage_ = resolve<FnAddImage>(moduleBase, rva::RVA_ImDrawList_AddImage, "AddImage", nullptr);

    const bool ok = getForegroundDrawList_ != nullptr && getIO_ != nullptr && addLine_ != nullptr &&
                    addCircle_ != nullptr && addCircleFilled_ != nullptr && addRect_ != nullptr &&
                    addRectFilled_ != nullptr && addTriangleFilled_ != nullptr &&
                    addPolyline_ != nullptr && addConvexPolyFilled_ != nullptr &&
                    addText_ != nullptr && calcTextSize_ != nullptr && pathArcTo_ != nullptr;
    SN2MM_INFO("painter init %s", ok ? "ok" : "FAILED");
    return ok;
}

namespace {

// Width and height of this process's main window, in client pixels.
//
// The rule lives in ui/gamewindow.cpp so the mouse layer and the painter cannot
// drift apart; it was duplicated once and both copies picked the loader's helper
// console. The client rect is ground truth because ImGuiIO::DisplaySize is the
// framebuffer (3840x2160 while the client is 2560x1600 at 150%).
bool clientSizeOf(float* outW, float* outH) { return gameClientSize(outW, outH); }

}  // namespace

void Painter::beginFrame(void* drawList) {
    // The loader owns the ImGui::Render detour and hands the live foreground
    // draw list to every registered callback. Prefer it: it is the same pointer
    // GetForegroundDrawList would return, obtained by the code that actually
    // knows a frame is in progress. The local resolution below stays as a
    // fallback so this class still works when driven directly by a test.
    drawList_ = drawList;
    if (drawList_ == nullptr && getForegroundDrawList_ != nullptr) {
        drawList_ = getForegroundDrawList_();
    }

    // Prefer the window's own client rect; fall back to ImGui's opinion only if
    // the window cannot be found (which would be a surprise, but a wrong fallback
    // is better than no anchor at all).
    bool fromWindow = clientSizeOf(&width_, &height_);
    clientSizeValid_ = fromWindow;
    if (!fromWindow && getIO_ != nullptr) {
        const ImGuiIOHead* io = getIO_();
        if (io != nullptr && io->DisplaySize.x > 1.0f && io->DisplaySize.y > 1.0f) {
            width_ = io->DisplaySize.x;
            height_ = io->DisplaySize.y;
        }
    }

    // Deliberately NOT calling allowVtxOffset() here.
    //
    // Setting ImDrawListFlags_AllowVtxOffset makes ImGui split an oversized
    // batch into several commands and carry the vertex base in
    // ImDrawCmd::VtxOffset. The game's renderer never declares
    // ImGuiBackendFlags_RendererHasVtxOffset (measured: io.BackendFlags is 0x0),
    // so it ignores that field and every command after the first indexes the
    // vertex buffer from zero - the map tears worse than before. Measured on
    // 2026-12-13: with the flag set the panel showed diagonal stripes and a
    // black bottom-right quadrant; without it the overflow is at least
    // predictable.
    //
    // The real fix is to stay under the 65535 limit, which is what the big
    // map's own budgets do. See kMaxBasemapRects in ui/bigmap.cpp.

    // Record the size AddText would use on its own, so the UI can express text
    // sizes as multiples of the game's font rather than hardcoded pixels that
    // break when the player changes UI scale.
    if (drawList_ != nullptr) {
        auto* shared =
            *reinterpret_cast<float**>(static_cast<char*>(drawList_) + kDrawListSharedDataOffset);
        if (shared != nullptr) {
            const float size = *reinterpret_cast<float*>(
                reinterpret_cast<char*>(shared) + kSharedDataFontSizeOffset);
            if (size > 1.0f && size < 512.0f) {
                // Log once: every text size in the UI is a multiple of this, so
                // knowing it turns "make the text bigger" into arithmetic.
                static float logged = 0.0f;
                if (size != logged) {
                    SN2MM_INFO("base font size is %.1f px (display %.0fx%.0f from %s)", size,
                               width_, height_, clientSizeValid_ ? "window" : "ImGui");
                    logged = size;
                }
                baseTextSize_ = size;
            }
        }
    }
}

Painter::DrawListStats Painter::drawListStats() const {
    DrawListStats stats;
    if (drawList_ == nullptr) {
        return stats;
    }
    const char* base = static_cast<const char*>(drawList_);
    stats.commands = *reinterpret_cast<const int*>(base + kDrawListCmdBufferSize);
    stats.indices = *reinterpret_cast<const int*>(base + kDrawListIdxBufferSize);
    stats.vertices = *reinterpret_cast<const int*>(base + kDrawListVtxBufferSize);
    stats.currentIdx = *reinterpret_cast<const unsigned*>(base + kDrawListCurrentIdx);
    stats.flags = *reinterpret_cast<const unsigned*>(base + kDrawListFlags);
    return stats;
}

int Painter::vertexHeadroom() const {
    if (drawList_ == nullptr) {
        return 0;
    }
    const int used = *reinterpret_cast<const int*>(
        static_cast<const char*>(drawList_) + kDrawListVtxBufferSize);
    return kMaxFrameVertices - used;
}

void Painter::addDrawCmd() {
    if (drawList_ == nullptr || addDrawCmd_ == nullptr) {
        return;
    }
    addDrawCmd_(drawList_);
}

bool Painter::vtxOffsetAllowed() const {
    if (drawList_ == nullptr) {
        return false;
    }
    const unsigned flags =
        *reinterpret_cast<const unsigned*>(static_cast<const char*>(drawList_) + kDrawListFlags);
    return (flags & kDrawListFlagsAllowVtxOffset) != 0;
}

void Painter::allowVtxOffset() {
    if (drawList_ == nullptr) {
        return;
    }
    auto* field =
        reinterpret_cast<unsigned*>(static_cast<char*>(drawList_) + kDrawListFlags);
    if ((*field & kDrawListFlagsAllowVtxOffset) == 0) {
        *field |= kDrawListFlagsAllowVtxOffset;
        // Once per process: this is a property of the game's draw list, not of a
        // frame, and the log is otherwise silent about why the map used to tear.
        static bool logged = false;
        if (!logged) {
            logged = true;
            // BackendFlags is the source of truth: ImGui only sets
            // AllowVtxOffset in a draw list's InitialFlags when the renderer
            // declared ImGuiBackendFlags_RendererHasVtxOffset (1 << 3). If that
            // bit is absent, forcing the draw list flag makes ImGui split
            // batches into commands whose VtxOffset the backend will ignore -
            // which would draw the later batches at the wrong place.
            unsigned backendFlags = 0;
            if (getIO_ != nullptr) {
                const ImGuiIOHead* io = getIO_();
                if (io != nullptr) {
                    backendFlags = static_cast<unsigned>(io->BackendFlags);
                }
            }
            SN2MM_INFO("draw list flags 0x%X -> 0x%X; io.BackendFlags 0x%X (RendererHasVtxOffset %s)",
                       *field & ~kDrawListFlagsAllowVtxOffset, *field, backendFlags,
                       (backendFlags & 0x8) != 0 ? "set" : "CLEAR");
        }
    }
}

void Painter::line(float x0, float y0, float x1, float y1, ImU32 col, float thickness) {
    if (drawList_ == nullptr || addLine_ == nullptr) {
        return;
    }
    addLine_(drawList_, ImVec2{x0, y0}, ImVec2{x1, y1}, col, thickness);
}

void Painter::circle(float cx, float cy, float radius, ImU32 col, float thickness) {
    if (drawList_ == nullptr || addCircle_ == nullptr) {
        return;
    }
    addCircle_(drawList_, ImVec2{cx, cy}, radius, col, 0, thickness);
}

void Painter::circleFilled(float cx, float cy, float radius, ImU32 col) {
    if (drawList_ == nullptr || addCircleFilled_ == nullptr) {
        return;
    }
    addCircleFilled_(drawList_, ImVec2{cx, cy}, radius, col, 0);
}

void Painter::rect(float x0, float y0, float x1, float y1, ImU32 col, float thickness) {
    if (drawList_ == nullptr || addRect_ == nullptr) {
        return;
    }
    addRect_(drawList_, ImVec2{x0, y0}, ImVec2{x1, y1}, col, 0.0f, 0, thickness);
}

void Painter::rectFilled(float x0, float y0, float x1, float y1, ImU32 col, float rounding) {
    if (drawList_ == nullptr || addRectFilled_ == nullptr) {
        return;
    }
    addRectFilled_(drawList_, ImVec2{x0, y0}, ImVec2{x1, y1}, col, rounding, 0);
}

void Painter::triangleFilled(float x0, float y0, float x1, float y1, float x2, float y2, ImU32 col) {
    if (drawList_ == nullptr || addTriangleFilled_ == nullptr) {
        return;
    }
    addTriangleFilled_(drawList_, ImVec2{x0, y0}, ImVec2{x1, y1}, ImVec2{x2, y2}, col);
}

void Painter::polyline(const ImVec2* pts, int count, ImU32 col, float thickness, bool closed) {
    if (drawList_ == nullptr || addPolyline_ == nullptr || pts == nullptr || count < 2) {
        return;
    }
    // ImDrawFlags_Closed == 1. Passing it closes the loop without duplicating
    // the first point, which keeps the segment count exact.
    addPolyline_(drawList_, pts, count, col, closed ? 1 : 0, thickness);
}

void Painter::image(std::uint64_t textureId, float x0, float y0, float x1, float y1, float u0,
                   float v0, float u1, float v1) {
    if (drawList_ == nullptr || addImage_ == nullptr || textureId == 0) {
        return;
    }
    // Only _TexID is filled: the module's id is what the renderer resolves, and
    // leaving _TexData null makes ImGui compare this against its own null
    // texture record and switch - which is the whole point of calling AddImage.
    const ImTextureRef tex{nullptr, textureId};
    addImage_(drawList_, &tex, ImVec2{x0, y0}, ImVec2{x1, y1}, ImVec2{u0, v0}, ImVec2{u1, v1},
              0xFFFFFFFFu);
}

void Painter::convexFilled(const ImVec2* pts, int count, ImU32 col) {
    if (drawList_ == nullptr || addConvexPolyFilled_ == nullptr || pts == nullptr || count < 3) {
        return;
    }
    addConvexPolyFilled_(drawList_, pts, count, col);
}

void Painter::text(float x, float y, ImU32 col, const char* text) {
    if (drawList_ == nullptr || addText_ == nullptr || text == nullptr) {
        return;
    }
    addText_(drawList_, ImVec2{x, y}, col, text, nullptr);
}

void Painter::textSized(float x, float y, ImU32 col, const char* text, float size) {
    if (drawList_ == nullptr || addText_ == nullptr || text == nullptr) {
        return;
    }
    if (size <= 0.0f) {
        addText_(drawList_, ImVec2{x, y}, col, text, nullptr);
        return;
    }

    // ImDrawList::AddText takes no size argument: it reads the size from
    // drawList->SharedData->FontSize (verified in the shipped binary at
    // 0x05FDB7B0 -> `mov 0x38(%rcx),%r10 ; movss 0x20(%r10),%xmm2`). The only
    // other way to pick a size is PushFont(ImFont*, size), which needs an
    // ImFont* we do not have and mutates ImGui's font stack, which the game
    // itself owns. Borrowing the field for the length of one call is the least
    // invasive option, and restoring it immediately keeps the game's own UI at
    // its normal size.
    auto* shared = *reinterpret_cast<float**>(static_cast<char*>(drawList_) + kDrawListSharedDataOffset);
    if (shared == nullptr) {
        addText_(drawList_, ImVec2{x, y}, col, text, nullptr);
        return;
    }
    float* fontSizeField =
        reinterpret_cast<float*>(reinterpret_cast<char*>(shared) + kSharedDataFontSizeOffset);
    const float previous = *fontSizeField;
    *fontSizeField = size;
    addText_(drawList_, ImVec2{x, y}, col, text, nullptr);
    *fontSizeField = previous;
}

namespace {

// Turns one glyph's 1bpp bitmap into filled rectangles. A horizontal run of set
// bits becomes one rectangle, which is what keeps the geometry count sane: a
// 16 px CJK glyph is a dense block, and one rectangle per pixel would be 150+
// vertices per character.
struct RunContext {
    Painter* painter;
    ImU32 colour;
};

// x/y arrive as the absolute top-left of the glyph's black box, so the runs are
// offsets from there.
void emitGlyph(void* user, const CjkGlyph& glyph, float x, float y) {
    auto* ctx = static_cast<RunContext*>(user);
    for (int row = 0; row < glyph.height; ++row) {
        const uint8_t* line = glyph.bits + row * glyph.stride;
        const float py = y + static_cast<float>(row);
        int col = 0;
        while (col < glyph.width) {
            // Skip to the next set bit.
            while (col < glyph.width && (line[col >> 3] & (0x80u >> (col & 7))) == 0) {
                ++col;
            }
            if (col >= glyph.width) {
                break;
            }
            const int start = col;
            while (col < glyph.width && (line[col >> 3] & (0x80u >> (col & 7))) != 0) {
                ++col;
            }
            ctx->painter->rectFilled(x + static_cast<float>(start), py,
                                     x + static_cast<float>(col), py + 1.0f, ctx->colour);
        }
    }
}

}  // namespace

// A string with no bytes above 0x7F cannot need a CJK glyph, and the game's own
// font draws it better than a bilevel GDI bitmap can: antialiased, kerned, and
// in one draw command instead of one rectangle per run of pixels. The map's
// point labels are all ASCII, so routing them through GDI would have made them
// both uglier and several times more expensive for no reason.
bool needsCjk(const char* utf8) {
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(utf8); *p != 0; ++p) {
        if (*p >= 0x80) {
            return true;
        }
    }
    return false;
}

int Painter::textCjkVertexEstimate(const char* utf8, float size) const {
    if (utf8 == nullptr || *utf8 == 0) {
        return 0;
    }
    int cjk = 0;
    int ascii = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(utf8); *p != 0; ++p) {
        if (*p < 0x80) {
            ++ascii;
        } else if ((*p & 0xC0) != 0x80) {
            // Lead byte of a multi-byte sequence: one glyph, counted once.
            ++cjk;
        }
    }
    // Measured on the shipped build: ~700 vertices per 4-glyph CJK label at
    // 13 px, ~2030 at 1.7x (22 px). That is ~size^2 per glyph. 1.1x margin
    // because dense glyphs (圈, 圖) have more runs than average. ASCII goes
    // through the game's font atlas and costs ~18 vertices per character.
    const float s = size > 1.0f ? size : 1.0f;
    const int perGlyph = static_cast<int>(s * s * 1.1f);
    return cjk * perGlyph + ascii * 18;
}

void Painter::textCjk(float x, float y, ImU32 col, const char* utf8, float size) {
    if (!ready() || utf8 == nullptr || *utf8 == '\0') {
        return;
    }
    if (!needsCjk(utf8)) {
        textSized(x, y, col, utf8, size);
        return;
    }
    // Hard guard: never let a label push the frame past ImGui's 16-bit index
    // limit. Overflow is silent and tears the whole frame (see beginFrame),
    // so dropping the label is the better failure mode.
    if (vertexHeadroom() < textCjkVertexEstimate(utf8, size)) {
        return;
    }
    RunContext ctx{this, col};
    cjkWalkGlyphs(utf8, size, x, y, &emitGlyph, &ctx);
}

float Painter::textCjkWidth(const char* utf8, float size) const {
    if (utf8 == nullptr || !needsCjk(utf8)) {
        const float base = baseTextSize_;
        return base > 0.0f ? textWidth(utf8) * (size / base) : 0.0f;
    }
    return cjkTextWidth(utf8, size);
}

void Painter::textSizedBold(float x, float y, ImU32 col, const char* text, float size) {
    if (drawList_ == nullptr || addText_ == nullptr || text == nullptr) {
        return;
    }
    if (size <= 0.0f) {
        addText_(drawList_, ImVec2{x, y}, col, text, nullptr);
        return;
    }

    auto* shared = *reinterpret_cast<float**>(static_cast<char*>(drawList_) + kDrawListSharedDataOffset);
    if (shared == nullptr) {
        addText_(drawList_, ImVec2{x, y}, col, text, nullptr);
        return;
    }
    float* fontSizeField =
        reinterpret_cast<float*>(reinterpret_cast<char*>(shared) + kSharedDataFontSizeOffset);
    const float previous = *fontSizeField;
    *fontSizeField = size;

    // Overstrike instead of a real bold face: the game loads a single weight, so
    // there is no bold ImFont to PushFont. Three passes a fraction of a pixel
    // apart thicken the stems without visibly smearing the glyph shapes. The
    // offset scales with the size so the weight stays consistent.
    const float d = size * 0.055f;
    addText_(drawList_, ImVec2{x, y}, col, text, nullptr);
    addText_(drawList_, ImVec2{x + d, y}, col, text, nullptr);
    addText_(drawList_, ImVec2{x + d * 0.5f, y + d * 0.5f}, col, text, nullptr);

    *fontSizeField = previous;
}

float Painter::textWidth(const char* text) const {
    if (calcTextSize_ == nullptr || text == nullptr) {
        return 0.0f;
    }
    // ImGui::CalcTextSize measures at GImGui->FontSize, which NewFrame keeps in
    // step with the draw list's shared font size, so the result is in the
    // game's base font size and the caller scales from there.
    ImVec2 measured{0.0f, 0.0f};
    calcTextSize_(&measured, text, nullptr, false, -1.0f);
    return measured.x;
}

void Painter::arc(float cx, float cy, float radius, float a0, float a1, ImU32 col,
                  float thickness, int segments) {
    if (drawList_ == nullptr || pathArcTo_ == nullptr || addPolyline_ == nullptr) {
        return;
    }
    if (segments < 2) {
        segments = 2;
    }
    // Build the arc as a polyline by hand instead of using PathArcTo +
    // PathStroke: the path API mutates ImDrawList state we would then have to
    // clear, and a stray path left open corrupts the game's own UI.
    static constexpr int kMaxSegments = 256;
    if (segments > kMaxSegments) {
        segments = kMaxSegments;
    }
    ImVec2 pts[kMaxSegments + 1];
    const float step = (a1 - a0) / static_cast<float>(segments);
    for (int i = 0; i <= segments; ++i) {
        const float a = a0 + step * static_cast<float>(i);
        pts[i] = ImVec2{cx + radius * std::cos(a), cy + radius * std::sin(a)};
    }
    addPolyline_(drawList_, pts, segments + 1, col, 0, thickness);
}

}  // namespace sn2mm
