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

    // Called once per frame from the draw callback. `drawList` is the
    // ImDrawList* the loader hands to every plugin - it owns the ImGui::Render
    // detour, so it is the one that knows a frame is live. When it is null the
    // painter draws nothing this frame rather than guessing a draw list of its
    // own.
    void beginFrame(void* drawList);

    // Screen size in pixels, with a sane fallback if ImGui reports nonsense.
    //
    // The client rect of the game's own window, not ImGuiIO::DisplaySize. The
    // two disagree on this build - DisplaySize reads 3840x2160 while the client
    // area is 1706x1066 - and the client rect is the one that is known to be
    // right, because a disc drawn 220 units across measures 219 px on screen.
    // ImGui's value is kept only as a fallback for when no window is found.
    float width() const { return width_; }
    float height() const { return height_; }

    // Whether width()/height() came from the window rather than from ImGui.
    bool haveClientSize() const { return clientSizeValid_; }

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

    // Text at an explicit pixel size. ImDrawList::AddText has no size argument -
    // it always uses the draw list's current font size - so this borrows that
    // field for the duration of the call and puts it straight back.
    void textSized(float x, float y, ImU32 col, const char* text, float size);

    // Same, thickened by drawing the glyphs a second and third time a fraction
    // of a pixel over. ImGui has no bold flag, and the game's own font has no
    // bold face loaded, so overstriking is the only way to match the weight of
    // the game's HUD text.
    void textSizedBold(float x, float y, ImU32 col, const char* text, float size);

    // Width of `text` at the game's own font size, in pixels. Multiply by
    // (size / baseTextSize()) to get the width at another size.
    float textWidth(const char* text) const;

    // UTF-8 text that may contain CJK, drawn by filling one rectangle per run of
    // set pixels (see render/cjkfont.h for why the game's font cannot do this).
    //
    // Kept as two methods on the painter rather than a separate drawing class so
    // call sites do not have to know which of the two paths a string takes: the
    // panels are full of mixed content - "深度 120 m" is one line with both - and
    // having every call site branch on the script would be a bug farm.
    void textCjk(float x, float y, ImU32 col, const char* utf8, float size);
    float textCjkWidth(const char* utf8, float size) const;

    // Upper-bound on the vertices one textCjk() call will emit. The CJK path
    // fills one rectangle (4 vertices) per horizontal run of set pixels, so a
    // glyph costs on the order of size*size vertices. Callers that draw a
    // variable number of labels ask this before spending the frame's budget,
    // and textCjk() itself refuses to draw when the frame's headroom is below
    // this estimate - the 16-bit index limit is silent and its overflow shows
    // up as a torn frame, which is strictly worse than a missing label.
    int textCjkVertexEstimate(const char* utf8, float size) const;

    // The size AddText would use on its own, refreshed every frame.
    float baseTextSize() const { return baseTextSize_; }

    // A textured quad, drawn with ImDrawList::AddImage. Four vertices whatever
    // the size of the texture, which is what makes the fullscreen basemap
    // affordable at full resolution: the rectangle path spent an 18 px block
    // per colour because the vertex budget could not pay for anything finer.
    //
    // `textureId` is the id the game's ImGui module hands out for a UTexture2D
    // (FImGuiTextureHandle::TextureId), not the UTexture2D pointer itself - see
    // render/texture.h. A zero id draws nothing, so a failed registration
    // degrades to the rectangle path rather than to a blank panel.
    void image(std::uint64_t textureId, float x0, float y0, float x1, float y1,
               float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f);

    // Closes the current draw command and starts a new one, so the geometry
    // that follows is indexed from zero again.
    //
    // This exists because ImGui indexes vertices with 16-bit values: a batch of
    // more than 65535 vertices cannot be expressed, and anything past the limit
    // is dropped without an error, which shows up as a panel drawn only halfway
    // or as diagonal tearing. The big map easily exceeds that - the terrain
    // alone is over 45000 vertices at 12000 rectangles - so it splits itself
    // into several commands with this.
    void addDrawCmd();

    // Whether the draw list was allowed to split batches by itself. When this is
    // false, ImDrawList::PrimReserve silently drops geometry past the 65535
    // vertex limit instead of starting a new command, so callers must split.
    bool vtxOffsetAllowed() const;

    // Turns on ImDrawListFlags_AllowVtxOffset for this draw list. Set once per
    // frame in beginFrame(); see the flag's comment there.
    void allowVtxOffset();

    // Ring-shaped sector, used for the view cone. Angles in radians.
    void arc(float cx, float cy, float radius, float a0, float a1, ImU32 col,
             float thickness = 1.0f, int segments = 48);

    // Live draw-list counters, read straight out of the ImDrawList this frame
    // is writing into. ImGui owns the vertex budget and silently stops emitting
    // geometry once the index buffer would overflow, so "did my panel get cut
    // off halfway" can only be answered from here rather than from how many
    // calls we made.
    struct DrawListStats {
        int vertices = 0;      // VtxBuffer.Size
        int indices = 0;       // IdxBuffer.Size
        int commands = 0;      // CmdBuffer.Size
        unsigned currentIdx = 0;  // _VtxCurrentIdx
        unsigned flags = 0;    // ImDrawListFlags
    };
    DrawListStats drawListStats() const;

    // Vertices the frame can still take before ImGui's 16-bit index runs out.
    //
    // The limit is not negotiable from inside the mod: the game's renderer does
    // not honour ImDrawCmd::VtxOffset, so a batch over 65535 vertices cannot be
    // split and the overflow is simply dropped (see beginFrame). Anything that
    // draws a variable amount of geometry - the big map's point labels above
    // all - has to ask this before it spends.
    //
    // The frame is shared with the game's own HUD and the loader, so the answer
    // is a ceiling to stay well under, not a target to fill.
    int vertexHeadroom() const;

private:
    void* drawList_ = nullptr;
    float width_ = 1920.0f;
    float height_ = 1080.0f;
    bool clientSizeValid_ = false;
    // The window handle lives in ui/gamewindow.cpp now, shared with the mouse
    // layer so both agree on which window is the game's.
    // Font size the game's own draw list is set to. Read back every frame in
    // beginFrame(); textSized() uses it as the reference for scaling.
    float baseTextSize_ = 13.0f;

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
    FnCalcTextSize calcTextSize_ = nullptr;
    FnPathArcTo pathArcTo_ = nullptr;
    FnAddDrawCmd addDrawCmd_ = nullptr;
    FnAddImage addImage_ = nullptr;
};

}  // namespace sn2mm
