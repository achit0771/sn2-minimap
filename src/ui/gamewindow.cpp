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

namespace {

// GetDpiForWindow/GetDpiForSystem are Windows 10 1607+; the mod still loads on
// older systems, so they are looked up at runtime rather than linked directly.
UINT windowDpi(HWND hwnd) {
    if (hwnd != nullptr) {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32 != nullptr) {
            using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
            auto fn = reinterpret_cast<GetDpiForWindowFn>(
                reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
            if (fn != nullptr) {
                const UINT dpi = fn(hwnd);
                if (dpi >= 96) {
                    return dpi;
                }
            }
        }
    }
    return 0;
}

UINT systemDpi() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        using GetDpiForSystemFn = UINT(WINAPI*)();
        auto fn = reinterpret_cast<GetDpiForSystemFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForSystem")));
        if (fn != nullptr) {
            const UINT dpi = fn();
            if (dpi >= 96) {
                return dpi;
            }
        }
    }
    return 0;
}

}  // namespace

float gameWindowDpiScale() {
    UINT dpi = windowDpi(gameWindow());
    if (dpi == 0) {
        dpi = systemDpi();
    }
    if (dpi < 96) {
        return 1.0f;
    }
    return static_cast<float>(dpi) / 96.0f;
}

float resolveUiScale(float overrideScale) {
    if (overrideScale > 0.0f) {
        if (overrideScale < 0.5f) {
            return 0.5f;
        }
        if (overrideScale > 4.0f) {
            return 4.0f;
        }
        return overrideScale;
    }
    return gameWindowDpiScale();
}

}  // namespace sn2mm
