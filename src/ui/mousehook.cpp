#include "ui/mousehook.h"

#include <windows.h>

#include <atomic>
#include <cmath>

#include "ui/gamewindow.h"
#include "util/log.h"

namespace sn2mm {

namespace {

// Why a low-level hook and not a window subclass.
//
// The first attempt subclassed the game window with SetWindowLongPtrW(GWLP_WNDPROC).
// That is the obvious way to see WM_MOUSEWHEEL, and it crashed the game with a
// stack overflow on the very first frame. The reason is that SN2Loader already
// subclasses the same window and re-checks it every frame - if GWLP_WNDPROC is
// not its own proc it assumes the engine replaced it, detaches, and re-attaches
// on top. So the chain became ours -> loader -> ours -> loader, forever, and the
// UE Sentry log shows exactly that: alternating USER32/dwmapi(dwmapi.dll is the
// loader's host name)/sn2-minimap frames until the stack ran out.
//
// WH_MOUSE_LL sidesteps the whole ownership question: it observes the mouse
// without owning any window, and it does not change what the game or the loader
// sees. The hook is delivered on the thread that installed it, so it needs a
// message pump of its own - hence the small thread below. Nothing in the hook
// proc blocks or allocates; it only stores a few atomics.
std::atomic<int> g_wheelMilli{0};      // accumulated notches * 1000
std::atomic<uint32_t> g_pressMask{0};  // bit i = button i went down
std::atomic<uint32_t> g_downMask{0};   // bit i = button i is held
std::atomic<bool> g_running{false};

// The disc to swallow mouse events in, in *screen* pixels. Screen space, not
// client space, because the hook proc runs on its own thread: converting there
// would call into the game's window from outside its message loop, and a hook
// that takes longer than LowLevelHooksTimeout is silently unhooked by Windows.
// Converting once per frame on the render thread is safe; the arithmetic below
// is not.
std::atomic<bool> g_consumeOn{false};
std::atomic<float> g_consumeCx{0.0f};
std::atomic<float> g_consumeCy{0.0f};
std::atomic<float> g_consumeR2{0.0f};
// Buttons whose press began inside the disc. Held buttons keep being swallowed
// until they come up, so a drag that starts on the map does not turn into a
// camera turn the moment the cursor leaves the circle.
std::atomic<uint32_t> g_swallowDown{0};
// How many presses were actually swallowed, ever. Diagnostic only: the count is
// what tells "the hook never saw the press" apart from "the press was seen but
// the gate was not applied", which look identical from the camera's behaviour.
std::atomic<uint32_t> g_swallowPresses{0};
// GetTickCount64 when the current swallow began, 0 when none is active.
std::atomic<ULONGLONG> g_swallowSinceMs{0};
// Where the pointer would be if the swallowed moves had gone through.
//
// A WH_MOUSE_LL hook that returns non-zero stops the event before it reaches the
// input queue, and that includes WM_MOUSEMOVE: swallowing a drag to keep the
// camera still also freezes the system cursor. GetCursorPos then keeps reporting
// the press point for the whole gesture, so a pan reads as a click that never
// moved and the map drops a mark where the drag started. The hook sees the
// intended position in MSLLHOOKSTRUCT::pt, so it records it here and the poll
// below prefers it while a swallow is in flight.
std::atomic<LONG> g_hookCursorX{0};
std::atomic<LONG> g_hookCursorY{0};
// GetTickCount64 of the last move the hook saw. The value is trusted only while
// it is fresh: if the hook is unhooked or the thread stalls, a stale position
// would freeze the pointer for good, and GetCursorPos is always the safer answer.
std::atomic<ULONGLONG> g_hookCursorMs{0};
std::atomic<bool> g_hookCursorValid{false};

bool insideConsumeDisc(const POINT& p) {
    if (!g_consumeOn.load(std::memory_order_relaxed)) {
        return false;
    }
    const float dx = static_cast<float>(p.x) - g_consumeCx.load(std::memory_order_relaxed);
    const float dy = static_cast<float>(p.y) - g_consumeCy.load(std::memory_order_relaxed);
    return dx * dx + dy * dy <= g_consumeR2.load(std::memory_order_relaxed);
}

HHOOK g_hook = nullptr;
DWORD g_threadId = 0;
HANDLE g_thread = nullptr;

void noteButton(int index, bool down) {
    const uint32_t bit = 1u << index;
    if (down) {
        // Only a genuine 0 -> 1 transition counts. Windows repeats nothing here,
        // but a hook can see a second down if the button is re-pressed inside a
        // frame; treating that as two clicks would jump the zoom twice.
        const uint32_t before = g_downMask.fetch_or(bit, std::memory_order_relaxed);
        if ((before & bit) == 0) {
            g_pressMask.fetch_or(bit, std::memory_order_relaxed);
        }
    } else {
        g_downMask.fetch_and(~bit, std::memory_order_relaxed);
    }
}

LRESULT CALLBACK lowLevelMouse(int code, WPARAM wparam, LPARAM lparam) {
    if (code != HC_ACTION) {
        return CallNextHookEx(g_hook, code, wparam, lparam);
    }

    const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lparam);
    const POINT where{info->pt.x, info->pt.y};

    if (wparam == WM_MOUSEMOVE) {
        // Recorded whether or not this move is swallowed: when it is not, the
        // value is simply the same as GetCursorPos, and when it is, this is the
        // only place the movement still exists.
        g_hookCursorX.store(info->pt.x, std::memory_order_relaxed);
        g_hookCursorY.store(info->pt.y, std::memory_order_relaxed);
        g_hookCursorMs.store(GetTickCount64(), std::memory_order_relaxed);
        g_hookCursorValid.store(true, std::memory_order_relaxed);
    }

    // Decide swallowing before any recording, so a swallowed click is not also
    // reported to the mod: one click must never both open the map and be read as
    // a click on the map.
    bool swallow = false;
    switch (wparam) {
        case WM_LBUTTONDOWN:
            if (insideConsumeDisc(where)) {
                g_swallowDown.fetch_or(1u << 0, std::memory_order_relaxed);
                g_swallowSinceMs.store(GetTickCount64(), std::memory_order_relaxed);
                g_swallowPresses.fetch_add(1, std::memory_order_relaxed);
                swallow = true;
            }
            break;
        case WM_LBUTTONUP:
            if ((g_swallowDown.fetch_and(~(1u << 0), std::memory_order_relaxed) & (1u << 0)) != 0) {
                g_swallowSinceMs.store(0, std::memory_order_relaxed);
                swallow = true;
            }
            break;
        case WM_MOUSEMOVE:
            // Only while a swallowed button is still held. Swallowing moves
            // whenever the cursor is merely over the disc would freeze the
            // camera the instant a right-drag for looking around crossed the
            // map, which is worse than the problem being fixed.
            if (g_swallowDown.load(std::memory_order_relaxed) != 0) {
                swallow = true;
            }
            break;
        case WM_MOUSEWHEEL:
            if (insideConsumeDisc(where)) {
                swallow = true;
            }
            break;
        default:
            break;
    }

    if (swallow) {
        // Still feed the mod's own state: this is how a click on the map is
        // seen at all, now that the game no longer receives it.
        switch (wparam) {
            case WM_LBUTTONDOWN:
                noteButton(0, true);
                break;
            case WM_LBUTTONUP:
                noteButton(0, false);
                break;
            case WM_MOUSEWHEEL: {
                const int delta = static_cast<short>(HIWORD(info->mouseData));
                g_wheelMilli.fetch_add(delta * 1000 / WHEEL_DELTA, std::memory_order_relaxed);
                break;
            }
            default:
                break;
        }
        return 1;
    }

    switch (wparam) {
        case WM_LBUTTONDOWN:
            noteButton(0, true);
            break;
        case WM_LBUTTONUP:
            noteButton(0, false);
            break;
        case WM_RBUTTONDOWN:
            noteButton(1, true);
            break;
        case WM_RBUTTONUP:
            noteButton(1, false);
            break;
        case WM_MBUTTONDOWN:
            noteButton(2, true);
            break;
        case WM_MBUTTONUP:
            noteButton(2, false);
            break;
        case WM_MOUSEWHEEL:
            // Deliberately NOT recorded. The hook swallows the wheel inside the
            // disc and lets it through everywhere else, so the game keeps its own
            // wheel. The zoom has to follow the same rule: recording every notch
            // here and trusting the map to be on screen would rewrite the range
            // while the player scrolls a hotbar or a menu, and the two rules would
            // drift apart the moment either one changed.
            break;
        default:
            break;
    }
    return CallNextHookEx(g_hook, code, wparam, lparam);
}

DWORD WINAPI hookThread(LPVOID) {
    g_threadId = GetCurrentThreadId();
    g_hook = SetWindowsHookExW(WH_MOUSE_LL, &lowLevelMouse, nullptr, 0);
    if (g_hook == nullptr) {
        SN2MM_WARN("mouse: SetWindowsHookEx failed (%lu)", GetLastError());
        g_running.store(false, std::memory_order_relaxed);
        return 0;
    }
    g_running.store(true, std::memory_order_relaxed);
    SN2MM_INFO("mouse: low-level hook installed");

    // Low-level hooks are delivered as messages to the installing thread, so it
    // has to pump. WM_QUIT (posted by mouseHookDetach) ends the loop.
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnhookWindowsHookEx(g_hook);
    g_hook = nullptr;
    g_running.store(false, std::memory_order_relaxed);
    return 0;
}

}  // namespace

void mouseHookEnsure() {
    if (g_thread != nullptr && g_running.load(std::memory_order_relaxed)) {
        return;
    }
    if (g_thread != nullptr) {
        // A previous attempt failed; start over rather than spin.
        WaitForSingleObject(g_thread, 1000);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    g_thread = CreateThread(nullptr, 0, &hookThread, nullptr, 0, nullptr);
    if (g_thread == nullptr) {
        SN2MM_WARN("mouse: cannot start hook thread (%lu)", GetLastError());
    }
}

void mouseHookPoll(MouseSample* out) {
    if (out == nullptr) {
        return;
    }
    const HWND hwnd = gameWindow();
    const uint32_t down = g_downMask.load(std::memory_order_relaxed);
    const uint32_t pressed = g_pressMask.exchange(0, std::memory_order_relaxed);
    const int wheelMilli = g_wheelMilli.exchange(0, std::memory_order_relaxed);

    for (int i = 0; i < 3; ++i) {
        out->down[i] = (down & (1u << i)) != 0;
        out->pressed[i] = (pressed & (1u << i)) != 0;
    }
    out->wheel = static_cast<float>(wheelMilli) / 1000.0f;

    // The hook reports presses anywhere on the desktop; the position is polled
    // rather than kept from the messages because a game that captures the cursor
    // stops generating WM_MOUSEMOVE, while GetCursorPos is always current.
    float x = 0.0f;
    float y = 0.0f;
    bool have = false;
    POINT cursor{};
    // While a press is being swallowed the system cursor is frozen at the press
    // point (see g_hookCursorX), so the hook's own last-seen position is the real
    // one. Outside a swallow GetCursorPos is authoritative and costs nothing.
    // While a press is being swallowed the system cursor is frozen at the press
    // point (see g_hookCursorX), so the hook's own last-seen position is the real
    // one. The window is not "while swallowed" but "recent": the release frame
    // clears the swallow bit, and that is exactly the frame that decides click
    // versus drag - reading the frozen GetCursorPos there reports the press point
    // and turns every pan into a click. Outside a swallow the two sources agree,
    // so preferring the fresh hook value costs nothing.
    constexpr ULONGLONG kHookCursorFreshMs = 250;
    if (hwnd != nullptr) {
        const ULONGLONG seen = g_hookCursorMs.load(std::memory_order_relaxed);
        const bool fresh = g_hookCursorValid.load(std::memory_order_relaxed) && seen != 0 &&
                           GetTickCount64() - seen <= kHookCursorFreshMs;
        if (fresh) {
            cursor.x = g_hookCursorX.load(std::memory_order_relaxed);
            cursor.y = g_hookCursorY.load(std::memory_order_relaxed);
            have = true;
        } else if (GetCursorPos(&cursor)) {
            have = true;
        }
        POINT client = cursor;
        if (have && ScreenToClient(hwnd, &client)) {
            x = static_cast<float>(client.x);
            y = static_cast<float>(client.y);
        }
    }
    out->x = x;
    out->y = y;

    // "Over the game" is a question about the cursor, not about the hook: a
    // wheel turn aimed at another application must not rewrite the zoom.
    bool over = false;
    if (have && hwnd != nullptr) {
        const HWND under = WindowFromPoint(cursor);
        over = under != nullptr && (under == hwnd || IsChild(hwnd, under));
        // Focus too, so a wheel turn in a window that merely overlaps the game
        // does not count.
        if (over && hwnd != GetForegroundWindow()) {
            over = false;
        }
    }
    out->overGame = over;
    if (!over) {
        for (int i = 0; i < 3; ++i) {
            out->down[i] = false;
            out->pressed[i] = false;
        }
        out->wheel = 0.0f;
    }

    // Safety net for the look-input gate. `g_swallowDown` is cleared by the
    // button-up message, but that message can be missed - a modal dialog, an
    // elevated window taking focus, the hook thread being unresponsive. Since the
    // gate disables the camera while it is set, a stuck bit would leave the
    // player unable to look around, which is far worse than a camera that turns
    // during one drag.
    //
    // The obvious net - "drop the swallow when GetAsyncKeyState says the button
    // is up" - does not work, and this is measured, not assumed: a press
    // swallowed by a WH_MOUSE_LL hook never reaches the system's input state, so
    // the state reads "up" for the very press we just swallowed. The net then
    // cancels the gate one frame after it engages. (probe_swallow_key_state.exe
    // reproduces it: async 0x0000 during a press the hook counted as swallowed.)
    // In the game that looked like the gate lasting 30 ms while the camera turned
    // 15.8 degrees.
    //
    // So the net is a bound on how long a press may stay swallowed, not a query
    // about the button. A map drag that is still held after this long is not a
    // drag any more; dropping the swallow costs one camera turn, never a dead
    // camera.
    constexpr ULONGLONG kMaxSwallowMs = 15000;
    if (g_swallowDown.load(std::memory_order_relaxed) != 0) {
        const ULONGLONG since = g_swallowSinceMs.load(std::memory_order_relaxed);
        if (since != 0 && GetTickCount64() - since > kMaxSwallowMs) {
            g_swallowDown.store(0, std::memory_order_relaxed);
            g_swallowSinceMs.store(0, std::memory_order_relaxed);
            SN2MM_INFO("gate: swallow timed out after %.1f s, dropping it",
                       static_cast<double>(kMaxSwallowMs) / 1000.0);
        }
    }
}

void mouseHookSetConsumeDisc(bool active, float cx, float cy, float radius) {
    // Off first, so a re-publish cannot be read half-updated with a new centre
    // and an old radius.
    g_consumeOn.store(false, std::memory_order_relaxed);
    if (active && radius > 0.0f) {
        g_consumeCx.store(cx, std::memory_order_relaxed);
        g_consumeCy.store(cy, std::memory_order_relaxed);
        g_consumeR2.store(radius * radius, std::memory_order_relaxed);
        g_consumeOn.store(true, std::memory_order_relaxed);
    } else {
        g_swallowDown.store(0, std::memory_order_relaxed);
        g_swallowSinceMs.store(0, std::memory_order_relaxed);
    }
    if (g_swallowDown.load(std::memory_order_relaxed) == 0) {
        g_hookCursorValid.store(false, std::memory_order_relaxed);
    }
}

bool mouseHookDiscDragActive() {
    // The disc going away must also drop the gate: the map closing mid-drag
    // would otherwise leave the camera disabled with no button left to release.
    return g_consumeOn.load(std::memory_order_relaxed) &&
           g_swallowDown.load(std::memory_order_relaxed) != 0;
}

uint32_t mouseHookSwallowedPresses() {
    return g_swallowPresses.load(std::memory_order_relaxed);
}

bool mouseHookConsumeDiscPublished() {
    return g_consumeOn.load(std::memory_order_relaxed);
}

void mouseHookDetach() {
    g_downMask.store(0, std::memory_order_relaxed);
    g_pressMask.store(0, std::memory_order_relaxed);
    g_wheelMilli.store(0, std::memory_order_relaxed);
    g_hookCursorValid.store(false, std::memory_order_relaxed);
    g_hookCursorMs.store(0, std::memory_order_relaxed);
    if (g_thread == nullptr) {
        return;
    }
    if (g_threadId != 0) {
        PostThreadMessageW(g_threadId, WM_QUIT, 0, 0);
    }
    WaitForSingleObject(g_thread, 2000);
    CloseHandle(g_thread);
    g_thread = nullptr;
    g_threadId = 0;
}

}  // namespace sn2mm
