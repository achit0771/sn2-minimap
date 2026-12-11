"""Dismiss the game's "Your game might not have exited correctly" dialog.

killing the process leaves the engine's fatal-error dialog up on the next
launch, and while it is up every click is swallowed: the game window still has
focus, the dialog is modal, and the clicks vanish into it. The window is a plain
top-level Win32 dialog titled "Error", not part of the game's ImGui overlay, so
it can be found and answered without screen coordinates - which is the point,
because the coordinates move with the DPI and the window position.

Tries, in order: a click on its default button (found by walking its children),
then BM_CLICK, then Enter to the focused child. Returns 0 when no dialog is up,
which is the normal case and not an error.
"""
import ctypes
import ctypes.wintypes as wt
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

BM_CLICK = 0x00F5
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
VK_RETURN = 0x0D


def find_error_dialogs():
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(hwnd, _):
        n = user32.GetWindowTextLengthW(hwnd)
        if n and user32.IsWindowVisible(hwnd):
            buf = ctypes.create_unicode_buffer(n + 1)
            user32.GetWindowTextW(hwnd, buf, n + 1)
            if buf.value.strip() == "Error":
                found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found


def children(hwnd):
    result = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(child, _):
        n = user32.GetWindowTextLengthW(child)
        buf = ctypes.create_unicode_buffer(max(n + 1, 2))
        user32.GetWindowTextW(child, buf, n + 1)
        rect = wt.RECT()
        user32.GetWindowRect(child, ctypes.byref(rect))
        result.append((child, buf.value, rect))
        return True

    user32.EnumChildWindows(hwnd, cb, 0)
    return result


def main():
    dialogs = find_error_dialogs()
    if not dialogs:
        print("no error dialog")
        return 0
    for hwnd in dialogs:
        print("dialog %#x" % hwnd)
        kids = children(hwnd)
        buttons = [k for k in kids if k[1].strip()]
        for child, text, rect in buttons:
            print("  child %#x %r rect=(%d,%d,%d,%d)" % (child, text, rect.left, rect.top,
                                                          rect.right, rect.bottom))
        # The dialog's only real control is its OK button; clicking its centre
        # with the OS cursor is what a user would do, and unlike PostMessage it
        # cannot be swallowed by a focus rule.
        target = buttons[0] if buttons else None
        if target is not None:
            child, _, rect = target
            cx = (rect.left + rect.right) // 2
            cy = (rect.top + rect.bottom) // 2
            user32.SetCursorPos(cx, cy)
            time.sleep(0.2)
            user32.mouse_event(0x0002, 0, 0, 0, 0)
            time.sleep(0.1)
            user32.mouse_event(0x0004, 0, 0, 0, 0)
            print("  clicked centre (%d,%d)" % (cx, cy))
        time.sleep(0.5)
        if user32.IsWindow(hwnd):
            print("  still up, trying BM_CLICK / Enter")
            if target is not None:
                user32.SendMessageW(target[0], BM_CLICK, 0, 0)
            time.sleep(0.4)
        if user32.IsWindow(hwnd):
            user32.PostMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0)
            user32.PostMessageW(hwnd, WM_KEYUP, VK_RETURN, 0)
            time.sleep(0.5)
        print("  gone" if not user32.IsWindow(hwnd) else "  STILL UP")
    return 0 if not find_error_dialogs() else 1


if __name__ == "__main__":
    sys.exit(main())
