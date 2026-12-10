#include "ui/gamewindow.h"

#include <cwchar>

namespace sn2mm {

namespace {

constexpr long kMinClientWidth = 320;
constexpr long kMinClientHeight = 240;

// A window whose class name contains this is the Unreal viewport; anything else
// in this process (the loader's console, tooltips, IME windows) is not.
bool looksUnreal(HWND hwnd) {
    wchar_t name[256] = {};
    const int n = GetClassNameW(hwnd, name, 255);
    if (n <= 0) {
        return false;
    }
    return std::wcsstr(name, L"Unreal") != nullptr;
}

HWND find() {
    struct Search {
        DWORD pid;
        HWND best;
        long bestScore;
    } search{GetCurrentProcessId(), nullptr, 0};

    EnumWindows(
        [](HWND candidate, LPARAM param) -> BOOL {
            auto* s = reinterpret_cast<Search*>(param);
            DWORD owner = 0;
            GetWindowThreadProcessId(candidate, &owner);
            if (owner != s->pid || !IsWindowVisible(candidate)) {
                return TRUE;
            }
            RECT rc{};
            if (!GetClientRect(candidate, &rc)) {
                return TRUE;
            }
            const long w = rc.right - rc.left;
            const long h = rc.bottom - rc.top;
            if (w < kMinClientWidth || h < kMinClientHeight) {
                return TRUE;
            }
            // Score: area, with the Unreal class promoted well above any other
            // window this process could own.
            long score = w * h;
            if (looksUnreal(candidate)) {
                score += 1L << 28;
            }
            if (score > s->bestScore) {
                s->bestScore = score;
                s->best = candidate;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));

    return search.best;
}

HWND g_cached = nullptr;

}  // namespace

HWND gameWindow() {
    if (g_cached != nullptr && !IsWindow(g_cached)) {
        g_cached = nullptr;
    }
    if (g_cached == nullptr) {
        g_cached = find();
    }
    return g_cached;
}

void gameWindowForget() { g_cached = nullptr; }

bool gameClientSize(float* outW, float* outH) {
    const HWND hwnd = gameWindow();
    if (hwnd == nullptr) {
        return false;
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

}  // namespace sn2mm
