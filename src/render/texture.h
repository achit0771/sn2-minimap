// texture.h - the baked map, uploaded once as a game texture.
//
// The fullscreen map started out painted as one rectangle per run of equal
// colour. That worked, but the detail it could show was set by the vertex
// budget, not by the data: at the default zoom the blocks came out 18 px
// wide, so a 13.9 m square of terrain got one flat colour, and the baked map
// (1.6 m per texel) was thrown away an order of magnitude at a time. Zooming
// in only made the blocks bigger.
//
// A texture costs four vertices for the whole panel, so the basemap can be
// the baked map at full resolution instead.
//
// The game has no ImGui DirectX backend - its ImGui module wraps engine
// textures. The path is therefore: UTexture2D::CreateTransient from a BGRA
// buffer, FImGuiModule::RegisterTexture to get an integer id, and
// ImDrawList::AddImage with that id. The id, not the texture pointer, is what
// the renderer resolves.
//
// Creation has to happen on the game thread: CreateTransient allocates a
// UObject. The draw callback runs on the render thread, so the upload is
// kicked off from the world tick and the map simply keeps drawing rectangles
// until it lands. That also covers a texture that never registers at all.

#ifndef SN2MM_RENDER_TEXTURE_H
#define SN2MM_RENDER_TEXTURE_H

#include <cstdint>
#include <string>

namespace sn2mm {

class MapTexture {
public:
    // Uploads the map once. Safe to call every tick: after the first attempt
    // it does nothing, and a failure is remembered rather than retried, so a
    // machine that cannot do this does not stall a frame every second.
    void ensure();

    // The id AddImage wants, or 0 while there is nothing to draw.
    std::uint64_t id() const { return id_; }
    bool ready() const { return id_ != 0; }

    // Texels across, for diagnostics and for the UV maths.
    int texels() const { return texels_; }
    const char* error() const { return error_.c_str(); }

private:
    bool attempted_ = false;
    std::uint64_t id_ = 0;
    int texels_ = 0;
    std::string error_;
};

// The one instance, mirroring mapAsset().
MapTexture& mapTexture();

}  // namespace sn2mm

#endif  // SN2MM_RENDER_TEXTURE_H