"""Hold or tap a key by posting window messages.

    key.py w 1.5        hold W for 1.5 s
    key.py e            tap E
    key.py --list       show the names this knows

WHY POSTING AND NOT SendInput: same reason as console.py. SendInput feeds the
raw-input stream, which is where the camera deltas come from, so every injected
keystroke risks nudging the view; PostMessage lands in the window procedure
instead. Whether the *game* honours those messages is the open question this
tool exists to answer - UE5's FWindowsApplication does translate WM_KEYDOWN into
key events, but it can also read the keyboard as raw input and ignore them.
Movement is the cheap test: hold W and watch `player raw:` in the loader log.
"""
import ctypes
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101

# name -> virtual key. Scancodes are looked up at runtime via MapVirtualKeyW so
# lParam stays consistent with the layout the game loaded.
KEYS = {
    "w": 0x57, "a": 0x41, "s": 0x53, "d": 0x44,
    "e": 0x45, "f": 0x46, "q": 0x51, "r": 0x52,
    "tab": 0x09, "space": 0x20, "escape": 0x1B, "return": 0x0D,
    "shift": 0x10, "control": 0x11, "c": 0x43, "m": 0x4D,
}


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


def down(hwnd, vk):
    scan = user32.MapVirtualKeyW(vk, 0)
    lparam = 1 | (scan << 16)
    user32.PostMessageW(hwnd, WM_KEYDOWN, ctypes.c_size_t(vk),
                        ctypes.c_ssize_t(lparam))


def up(hwnd, vk):
    scan = user32.MapVirtualKeyW(vk, 0)
    # Bits 30 and 31 set: previous state down, and the transition bit UE reads
    # to tell a release from a repeat.
    lparam = 1 | (scan << 16) | (1 << 30) | (1 << 31)
    user32.PostMessageW(hwnd, WM_KEYUP, ctypes.c_size_t(vk),
                        ctypes.c_ssize_t(lparam))


def main():
    if len(sys.argv) < 2 or sys.argv[1] == "--list":
        print(" ".join(sorted(KEYS)))
        return
    name = sys.argv[1].lower()
    if name not in KEYS:
        raise SystemExit(f"unknown key {name!r}; --list shows what works")
    hold = float(sys.argv[2]) if len(sys.argv) > 2 else 0.12
    vk = KEYS[name]

    hwnd = game_hwnd()
    if hwnd is None:
        raise SystemExit("game window not found")
    down(hwnd, vk)
    time.sleep(hold)
    up(hwnd, vk)
    print(f"key {name} held {hold:.2f}s")


if __name__ == "__main__":
    main()
