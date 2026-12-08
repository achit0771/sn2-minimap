// draw.h - the only place that touches ImGui.
//
// Everything above this layer speaks in plain geometry (screen-space points,
// colours, radii) so the minimap logic never sees an ImDrawList and never has
// to care which ImGui version the game shipped. If a future build breaks the
// ImGui ABI, this file is the only one that needs attention.
#pragma once

#include <cstdint>

#include "render/imgui_abi.h"

namespace sn2mm {

class Painter {
public:
    // Resolves every ImGui function pointer from the module base. Returns false
    // if any of them is null, in which case the mod stays idle instead of
    // crashing the game.
    bool init(uintptr_t moduleBase);

    bool ready() const { return drawList_ != nullptr && addLine_ != nullptr; }

    // Called from the NewFrame detour once per frame, after the original has
    // run. Refreshes the draw list pointer and the cached display size.
    void beginFrame();

    // Screen size in pixels, with a sane fallback if ImGui reports nonsense.
    float width() const { return width_; }
    float height() const { return height_; }

    void line(float x0, float y0, float x1, float y1, ImU32 col, float thickness = 1.0f);
    void circle(float cx, float cy, float radius, ImU32 col, float thickness = 1.0f);
    void circleFilled(float cx, float cy, float radius, ImU32 col);
    void rect(float x0, float y0, float x1, float y1, ImU32 col, float thickness = 1.0f);
    void rectFilled(float x0, float y0, float x1, float y1, ImU32 col, float rounding = 0.0f);
    void triangleFilled(float x0, float y0, float x1, float y1, float x2, float y2, ImU32 col);
    void polyline(const ImVec2* pts, int count, ImU32 col, float thickness = 1.0f,
                  bool closed = false);
    void convexFilled(const ImVec2* pts, int count, ImU32 col);
    void text(float x, float y, ImU32 col, const char* text);

    // Ring-shaped sector, used for the view cone. Angles in radians.
    void arc(float cx, float cy, float radius, float a0, float a1, ImU32 col,
             float thickness = 1.0f, int segments = 48);

private:
    void* drawList_ = nullptr;
    float width_ = 1920.0f;
    float height_ = 1080.0f;

    FnGetForegroundDrawList getForegroundDrawList_ = nullptr;
    FnGetIO getIO_ = nullptr;
    FnAddLine addLine_ = nullptr;
    FnAddCircle addCircle_ = nullptr;
    FnAddCircleFilled addCircleFilled_ = nullptr;
    FnAddRect addRect_ = nullptr;
    FnAddRectFilled addRectFilled_ = nullptr;
    FnAddTriangleFilled addTriangleFilled_ = nullptr;
    FnAddPolyline addPolyline_ = nullptr;
    FnAddConvexPolyFilled addConvexPolyFilled_ = nullptr;
    FnAddText addText_ = nullptr;
    FnPathArcTo pathArcTo_ = nullptr;
};

}  // namespace sn2mm
