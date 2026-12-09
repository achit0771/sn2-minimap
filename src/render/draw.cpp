#include "render/draw.h"

#include <windows.h>

#include <cmath>

#include "offsets.h"
#include "util/log.h"

namespace sn2mm {

namespace {

// Byte offsets into ImDrawList / ImDrawListSharedData, read off the shipped
// binary's ImGui. They are stable for this ImGui version and only ever used to
// borrow the font size for a single AddText call.
constexpr std::ptrdiff_t kDrawListSharedDataOffset = 0x38;
constexpr std::ptrdiff_t kSharedDataFontSizeOffset = 0x20;

template <typename T>
T resolve(uintptr_t base, uintptr_t rva, const char* name) {
    T fn = reinterpret_cast<T>(base + rva);
    if (fn == nullptr) {
        SN2MM_ERROR("failed to resolve %s (rva 0x%llX)", name,
                    static_cast<unsigned long long>(rva));
    }
    return fn;
}

}  // namespace

bool Painter::init(uintptr_t moduleBase) {
    getForegroundDrawList_ =
        resolve<FnGetForegroundDrawList>(moduleBase, rva::RVA_ImGui_GetForegroundDrawList,
                                         "ImGui::GetForegroundDrawList");
    getIO_ = resolve<FnGetIO>(moduleBase, rva::RVA_ImGui_GetIO, "ImGui::GetIO");
    addLine_ = resolve<FnAddLine>(moduleBase, rva::RVA_ImDrawList_AddLine, "AddLine");
    addCircle_ = resolve<FnAddCircle>(moduleBase, rva::RVA_ImDrawList_AddCircle, "AddCircle");
    addCircleFilled_ = resolve<FnAddCircleFilled>(moduleBase, rva::RVA_ImDrawList_AddCircleFilled,
                                                  "AddCircleFilled");
    addRect_ = resolve<FnAddRect>(moduleBase, rva::RVA_ImDrawList_AddRect, "AddRect");
    addRectFilled_ = resolve<FnAddRectFilled>(moduleBase, rva::RVA_ImDrawList_AddRectFilled,
                                              "AddRectFilled");
    addTriangleFilled_ = resolve<FnAddTriangleFilled>(moduleBase, rva::RVA_ImDrawList_AddTriangleFilled,
                                                      "AddTriangleFilled");
    addPolyline_ = resolve<FnAddPolyline>(moduleBase, rva::RVA_ImDrawList_AddPolyline, "AddPolyline");
    addConvexPolyFilled_ = resolve<FnAddConvexPolyFilled>(
        moduleBase, rva::RVA_ImDrawList_AddConvexPolyFilled, "AddConvexPolyFilled");
    addText_ = resolve<FnAddText>(moduleBase, rva::RVA_ImDrawList_AddText, "AddText");
    calcTextSize_ = resolve<FnCalcTextSize>(moduleBase, rva::RVA_ImGui_CalcTextSize, "CalcTextSize");
    pathArcTo_ = resolve<FnPathArcTo>(moduleBase, rva::RVA_ImDrawList_PathArcTo, "PathArcTo");

    const bool ok = getForegroundDrawList_ != nullptr && getIO_ != nullptr && addLine_ != nullptr &&
                    addCircle_ != nullptr && addCircleFilled_ != nullptr && addRect_ != nullptr &&
                    addRectFilled_ != nullptr && addTriangleFilled_ != nullptr &&
                    addPolyline_ != nullptr && addConvexPolyFilled_ != nullptr &&
                    addText_ != nullptr && calcTextSize_ != nullptr && pathArcTo_ != nullptr;
    SN2MM_INFO("painter init %s", ok ? "ok" : "FAILED");
    return ok;
}

namespace {

// Width and height of this process's main window, in client pixels, or false if
// no such window could be found.
//
// This exists because ImGuiIO::DisplaySize cannot be trusted here: it reads
// 3840x2160 while the client area is 1706x1066. The window's client rect is
// ground truth - a disc configured 220 units across measures 219 px on a
// screenshot of that window - so the window is asked directly instead of
// interpreting ImGui's struct layout, which differs between builds anyway.
bool clientSizeOf(void** cachedWindow, float* outW, float* outH) {
    // A cached handle is reused only while the window is still alive; the game
    // recreates its window when the player changes display mode.
    HWND hwnd = static_cast<HWND>(*cachedWindow);
    if (hwnd != nullptr && !IsWindow(hwnd)) {
        *cachedWindow = nullptr;
        hwnd = nullptr;
    }

    if (hwnd == nullptr) {
        struct Search {
            DWORD pid;
            HWND best;
            long bestArea;
        } search{GetCurrentProcessId(), nullptr, 0};

        EnumWindows(
            [](HWND candidate, LPARAM param) -> BOOL {
                auto* s = reinterpret_cast<Search*>(param);
                DWORD owner = 0;
                GetWindowThreadProcessId(candidate, &owner);
                if (owner != s->pid || !IsWindowVisible(candidate)) {
                    return TRUE;
                }
                // Skip our own helper console and any tool window; the game
                // window is the one with a client area big enough to draw in.
                RECT rc{};
                if (!GetClientRect(candidate, &rc)) {
                    return TRUE;
                }
                const long area = (rc.right - rc.left) * (rc.bottom - rc.top);
                if (area > s->bestArea) {
                    s->bestArea = area;
                    s->best = candidate;
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&search));

        hwnd = search.best;
        if (hwnd == nullptr) {
            return false;
        }
        *cachedWindow = hwnd;
    }

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) {
        return false;
    }
    const float w = static_cast<float>(rc.right - rc.left);
    const float h = static_cast<float>(rc.bottom - rc.top);
    if (w < 2.0f || h < 2.0f) {
        return false;
    }
    *outW = w;
    *outH = h;
    return true;
}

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
    const bool fromWindow = clientSizeOf(&gameWindow_, &width_, &height_);
    clientSizeValid_ = fromWindow;
    if (!fromWindow && getIO_ != nullptr) {
        const ImGuiIOHead* io = getIO_();
        if (io != nullptr && io->DisplaySize.x > 1.0f && io->DisplaySize.y > 1.0f) {
            width_ = io->DisplaySize.x;
            height_ = io->DisplaySize.y;
        }
    }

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
