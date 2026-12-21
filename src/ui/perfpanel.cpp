// perfpanel.cpp - the F3 performance overlay.
#include "ui/perfpanel.h"

#include <windows.h>

#include <cstdio>

#include "render/basemap_resources.h"
#include "ui/gamewindow.h"

namespace sn2mm {

namespace {

float g_frameMs = 0.0f;
float g_intervalMs = 0.0f;

// Exponential smoothing, so a single stalled frame does not make the readout
// flash a number that is not representative.
constexpr float kSmoothing = 0.1f;

}  // namespace

void perfPanelSample(float frameMs) {
    if (frameMs >= 0.0f) {
        g_frameMs = (g_frameMs <= 0.0f) ? frameMs : g_frameMs + (frameMs - g_frameMs) * kSmoothing;
    }

    static LARGE_INTEGER freq{};
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    static LARGE_INTEGER last{};
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (last.QuadPart != 0 && freq.QuadPart != 0) {
        const float dt = 1000.0f * static_cast<float>(now.QuadPart - last.QuadPart) /
                         static_cast<float>(freq.QuadPart);
        // A pause (alt-tab, pausing in a menu) must not drag the average down.
        if (dt > 0.0f && dt < 1000.0f) {
            g_intervalMs =
                (g_intervalMs <= 0.0f) ? dt : g_intervalMs + (dt - g_intervalMs) * kSmoothing;
        }
    }
    last = now;
}

void perfPanelDraw(Painter& p, const Config& cfg) {
    if (!cfg.showPerf) {
        return;
    }
    // The panel itself costs vertices. If the frame is nearly full, showing the
    // numbers would push it over the 16-bit index limit and tear the frame -
    // the one thing this panel exists to witness.
    if (p.vertexHeadroom() < 1024) {
        return;
    }

    const float s = resolveUiScale(cfg.uiScale);
    const float base = p.baseTextSize();
    const float size = base * 0.85f * s;
    const float scale = (base > 0.0f) ? (size / base) : 1.0f;
    const float lineH = size + 4.0f * s;
    const float pad = 8.0f * s;

    const Painter::DrawListStats st = p.drawListStats();
    const float fps = (g_intervalMs > 0.0f) ? 1000.0f / g_intervalMs : 0.0f;

    constexpr int kLines = 4;
    char lines[kLines][128]{};
    std::snprintf(lines[0], sizeof(lines[0]), "perf  draw %.3f ms  frame %.2f ms  %.0f fps",
                  static_cast<double>(g_frameMs), static_cast<double>(g_intervalMs),
                  static_cast<double>(fps));
    std::snprintf(lines[1], sizeof(lines[1]), "vtx %d  idx %d  cmd %d  headroom %d", st.vertices,
                  st.indices, st.commands, p.vertexHeadroom());
    std::snprintf(lines[2], sizeof(lines[2]), "ui scale %.2f  %s  (F3)", static_cast<double>(s),
                  cfg.uiScale > 0.0f ? "locked" : "auto");
    const auto view = basemapResources().view();
    if (view.stage == BasemapStage::Textured) {
        const auto bytes = 4ULL * view.texels * view.texels;
        std::snprintf(lines[3], sizeof(lines[3]), "map  %d px  BGRA %.1f MiB  CPU mips 0",
                      view.texels, static_cast<double>(bytes) / 1048576.0);
    } else if (view.stage == BasemapStage::Rectangles) {
        std::snprintf(lines[3], sizeof(lines[3]), "map  rectangles  CPU mips %.2f MiB",
                      static_cast<double>(view.asset->pixelBytes()) / 1048576.0);
    } else {
        const char* status = view.stage == BasemapStage::Idle ? "idle"
                             : view.stage == BasemapStage::Unavailable ? "unavailable"
                             : view.stage == BasemapStage::Uploading ? "uploading"
                                                                    : "loading";
        std::snprintf(lines[3], sizeof(lines[3]), "map  %s", status);
    }

    float maxW = 0.0f;
    for (int i = 0; i < kLines; ++i) {
        const float w = p.textWidth(lines[i]) * scale;
        if (w > maxW) {
            maxW = w;
        }
    }

    const float w = maxW + pad * 2.0f;
    const float h = lineH * static_cast<float>(kLines) + pad * 2.0f;
    const float x0 = pad;
    const float y0 = p.height() - h - pad;

    p.rectFilled(x0, y0, x0 + w, y0 + h, 0xB0000000u, 4.0f * s);
    p.rect(x0, y0, x0 + w, y0 + h, cfg.colBorder, 1.0f * s);
    for (int i = 0; i < kLines; ++i) {
        p.textSized(x0 + pad, y0 + pad + lineH * static_cast<float>(i), cfg.colText, lines[i], size);
    }
}

}  // namespace sn2mm
