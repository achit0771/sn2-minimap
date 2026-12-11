"""Type one command into the loader's console and press Enter.

    console.py "recipe-count"

WHY PostMessage AND NOT SendInput: SendInput goes through the raw-input path -
exactly where the game reads its camera deltas - and the loader's console reads
WM_CHAR from the window procedure. Verified the hard way: SendInput with both
scancodes and virtual keys left the console closed, while PostMessage(WM_KEYDOWN,
VK_OEM_3) opened it on the first try. Posting also means the click and the
camera are never involved, so running a command cannot nudge the view.

Characters go in as WM_CHAR, which is what the shell's `feed` is driven by once
`g_char_events` is set; WM_KEYDOWN alone only helps the loader's own fallback
path and would depend on the keyboard layout being loaded in this process.
"""
import ctypes
import ctypes.wintypes as wt
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
WM_CHAR = 0x0102
VK_OEM_3 = 0xC0
VK_RETURN = 0x0D


def game_hwnd():
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(hwnd, _):
        n = user32.GetWindowTextLengthW(hwnd)
        if n and user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(n + 1)
            user32.GetWindowTextW(hwnd, buf, n + 1)
            if buf.value.startswith("Subnautica"):
                found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found[0] if found else None


def post(hwnd, msg, wparam, lparam=1):
    return user32.PostMessageW(hwnd, msg, ctypes.c_size_t(wparam),
                               ctypes.c_ssize_t(lparam))


def key(hwnd, vk):
    post(hwnd, WM_KEYDOWN, vk)
    time.sleep(0.02)
    post(hwnd, WM_KEYUP, vk, 0xC0000001)


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: console.py <command text> | --toggle")
    if sys.argv[1] == "--toggle":
        # Passing "~" as *text* types a tilde character into the input line
        # instead of toggling: characters go in as WM_CHAR, and the toggle only
        # listens for WM_KEYDOWN. Hence a separate flag.
        hwnd = game_hwnd()
        if hwnd is None:
            raise SystemExit("game window not found")
        key(hwnd, VK_OEM_3)
        print("toggled console")
        return
    text = sys.argv[1]

    hwnd = game_hwnd()
    if hwnd is None:
        raise SystemExit("game window not found")
    if user32.GetForegroundWindow() != hwnd:
        print("warning: game is not foreground; the console may not be visible")

    # `~` toggles. If the console happens to be open already this closes it, so
    # the caller is expected to have opened it - hence the explicit argument.
    if len(sys.argv) > 2 and sys.argv[2] == "--open":
        key(hwnd, VK_OEM_3)
        time.sleep(0.8)

    for ch in text:
        post(hwnd, WM_CHAR, ord(ch))
        time.sleep(0.015)
    time.sleep(0.2)
    key(hwnd, VK_RETURN)
    print(f"typed: {text}")


if __name__ == "__main__":
    main()
