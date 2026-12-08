// imgui_abi.h - the slice of ImGui's ABI we call into.
//
// We do not link ImGui. The game already has it loaded, so we resolve the few
// functions we need by RVA (see offsets.h) and declare just enough structure to
// call them correctly on Win64:
//
//   * ImVec2 is two floats, passed by reference.
//   * Every ImDrawList method is a member function, so `this` arrives in RCX.
//   * ImU32 colours are 0xAABBGGRR (note: alpha first, red last).
//
// If ImGui changes its packing convention in a future game build, colours will
// look wrong but nothing will crash - that is the failure mode we want.
#pragma once

#include <cstdint>

namespace sn2mm {

struct ImVec2 {
    float x;
    float y;
};

using ImU32 = std::uint32_t;
using ImDrawFlags = int;
using ImDrawListFlags = int;

// ImGuiIO is huge and version-dependent. We only ever read DisplaySize, which
// sits at a fixed offset in every ImGui release since 1.60 because ConfigFlags
// and BackendFlags (two ints) precede it. Reading anything past this would be
// gambling on the layout, so we stop here.
struct ImGuiIOHead {
    int ConfigFlags;
    int BackendFlags;
    ImVec2 DisplaySize;
};

inline ImU32 rgba(int r, int g, int b, int a = 255) {
    return (static_cast<ImU32>(a) << 24) | (static_cast<ImU32>(b) << 16) |
           (static_cast<ImU32>(g) << 8) | static_cast<ImU32>(r);
}

// --- function pointer types, matched to the MSVC decorated names in the PDB --

using FnGetForegroundDrawList = void* (*)();  // ImDrawList* ImGui::GetForegroundDrawList()
using FnGetIO = ImGuiIOHead* (*)();           // ImGuiIO& ImGui::GetIO()

using FnAddLine = void (*)(void* self, const ImVec2& a, const ImVec2& b, ImU32 col, float thickness);
using FnAddCircle = void (*)(void* self, const ImVec2& center, float radius, ImU32 col,
                             int segments, float thickness);
using FnAddCircleFilled = void (*)(void* self, const ImVec2& center, float radius, ImU32 col,
                                   int segments);
using FnAddRect = void (*)(void* self, const ImVec2& min, const ImVec2& max, ImU32 col,
                           float rounding, ImDrawFlags flags, float thickness);
using FnAddRectFilled = void (*)(void* self, const ImVec2& min, const ImVec2& max, ImU32 col,
                                 float rounding, ImDrawFlags flags);
using FnAddTriangleFilled = void (*)(void* self, const ImVec2& a, const ImVec2& b,
                                     const ImVec2& c, ImU32 col);
using FnAddPolyline = void (*)(void* self, const ImVec2* points, int num_points, ImU32 col,
                               ImDrawFlags flags, float thickness);
using FnAddConvexPolyFilled = void (*)(void* self, const ImVec2* points, int num_points, ImU32 col);
using FnAddText = void (*)(void* self, const ImVec2& pos, ImU32 col, const char* begin,
                           const char* end);

// ImVec2 ImGui::CalcTextSize(const char*, const char*, bool, float).
//
// A free function returning an 8-byte aggregate, so MSVC hands it a hidden
// result pointer in RCX and shifts the arguments along: text lands in RDX,
// text_end in R8, the bool in R9b, and wrap_width - being the fifth argument -
// goes to the stack. Verified against the shipped binary at 0x05FED240, where
// the empty-text path is literally `movss %xmm2,0x4(%rbx) ; movl $0x0,(%rbx)`
// with %rbx loaded from %rcx, and wrap_width is read back as `movss 0x70(%rsp)`.
using FnCalcTextSize = void (*)(ImVec2* out, const char* text, const char* text_end, bool hide_hash,
                                float wrap_width);
using FnPathArcTo = void (*)(void* self, const ImVec2& center, float radius, float a_min,
                             float a_max, int segments);

}  // namespace sn2mm
