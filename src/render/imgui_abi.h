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

#include <cstddef>
#include <cstdint>

namespace sn2mm {

struct ImVec2 {
    float x;
    float y;
};

using ImU32 = std::uint32_t;
using ImDrawFlags = int;
using ImDrawListFlags = int;

// ImGuiIO, up to the mouse fields.
//
// This used to stop at DisplaySize, with a comment saying anything past it was
// gambling on the layout. That was true while the layout was a guess. It is not
// a guess any more: the game ships a PDB, and `tools/pdb_members.py ImGuiIO`
// dumps all 125 members with their offsets (ImGuiIO is 3032 bytes, 0xBD8). The
// fields below are copied from that dump, and every offset is pinned by a
// static_assert so a rebuild against a different ImGui cannot silently read the
// wrong bytes.
//
// Gaps are explicit padding rather than an assumed struct, because the bytes in
// them belong to fields we do not use - and a struct that simply omitted them
// would shift everything after it.
struct ImGuiIO {
    int ConfigFlags;   // +0x0000
    int BackendFlags;  // +0x0004
    ImVec2 DisplaySize;  // +0x0008
    unsigned char padding0[0x00A8 - 0x0010];  // DisplayFramebufferScale .. BackendLanguageUserData

    unsigned char WantCaptureMouse;     // +0x00A8  bool
    unsigned char WantCaptureKeyboard;  // +0x00A9  bool
    unsigned char padding1[0x00C4 - 0x00AA];

    ImVec2 MouseDelta;  // +0x00C4
    unsigned char padding2[0x00D8 - 0x00CC];  // Ctx pointer at +0x00D0

    ImVec2 MousePos;             // +0x00D8
    unsigned char MouseDown[5];  // +0x00E0  bool[5], left/right/middle/x1/x2
    unsigned char padding3[0x00E8 - 0x00E5];

    float MouseWheel;   // +0x00E8
    float MouseWheelH;  // +0x00EC

    bool wantsMouse() const { return WantCaptureMouse != 0; }
};

static_assert(offsetof(ImGuiIO, DisplaySize) == 0x0008, "ImGuiIO::DisplaySize moved");
static_assert(offsetof(ImGuiIO, WantCaptureMouse) == 0x00A8, "ImGuiIO::WantCaptureMouse moved");
static_assert(offsetof(ImGuiIO, MouseDelta) == 0x00C4, "ImGuiIO::MouseDelta moved");
static_assert(offsetof(ImGuiIO, MousePos) == 0x00D8, "ImGuiIO::MousePos moved");
static_assert(offsetof(ImGuiIO, MouseDown) == 0x00E0, "ImGuiIO::MouseDown moved");
static_assert(offsetof(ImGuiIO, MouseWheel) == 0x00E8, "ImGuiIO::MouseWheel moved");

// The name this struct had while it really was just a head. Kept so the
// fallback path in Painter::beginFrame() reads the same type as everything else.
using ImGuiIOHead = ImGuiIO;

inline ImU32 rgba(int r, int g, int b, int a = 255) {
    return (static_cast<ImU32>(a) << 24) | (static_cast<ImU32>(b) << 16) |
           (static_cast<ImU32>(g) << 8) | static_cast<ImU32>(r);
}

// ImTextureRef, ImGui 1.92 and later (16 bytes, verified against the PDB).
//
// Older ImGui had a single 64-bit ImTextureID here. This build carries two
// fields: a pointer to the ImGui-side texture record, and the raw id the
// backend uses. AddImage compares both against the command header, so filling
// in only _TexID is enough to switch textures - and it has to be the id the
// module hands out (FImGuiTextureHandle::TextureId), not the UTexture2D
// pointer, because that is what the game's renderer resolves.
struct ImTextureRef {
    void* _TexData = nullptr;         // +0x00 ImTextureData*
    std::uint64_t _TexID = 0;         // +0x08 ImTextureID
};

static_assert(sizeof(ImTextureRef) == 16, "ImTextureRef is 16 bytes");
static_assert(offsetof(ImTextureRef, _TexID) == 0x08, "ImTextureRef::_TexID moved");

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

// void ImDrawList::AddDrawCmd(). Closes the command currently being built and
// starts a fresh one, so the vertices that follow begin at index 0 again.
using FnAddDrawCmd = void (*)(void* self);

// void ImDrawList::AddImage(ImTextureRef tex_ref, const ImVec2& p_min, const
// ImVec2& p_max, const ImVec2& uv_min, const ImVec2& uv_max, ImU32 col).
//
// The texture reference is passed BY POINTER, not by value, even though the
// declaration reads as by-value: disassembly of 0x05FDF340 uses RDX as a
// pointer immediately (cmp against _CmdHeader.TexRef._TexID at 0x78 of the
// draw list, then against _TexData at 0x70). A 16-byte aggregate would have
// gone in RDX:R8 by value; a bare pointer would not be compared field by
// field. The rest is the usual RCX/RDX/R8/R9 window, so p_min is in R8 and
// p_max in R9, with uv_min, uv_max and col on the stack.
using FnAddImage = void (*)(void* self, const ImTextureRef* tex_ref, const ImVec2& p_min,
                            const ImVec2& p_max, const ImVec2& uv_min, const ImVec2& uv_max,
                            ImU32 col);

}  // namespace sn2mm
