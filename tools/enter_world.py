"""Launch the game, get into the saved world, and wait for the grid to fill.

The menu is not a fixed click sequence: with a profile already selected the game
opens on a "继续" (continue) button instead of the new-game path, and each screen
takes a variable time to appear. So this captures the window, decides which
screen it is looking at, and clicks that screen's button - looping until the log
says the world changed.

Landmarks come from the log, not the screen:
  * "world changed" only fires when the height cache discards itself on a world
    change, so the menu's own backdrop world (which also reports terrain groups)
    cannot be mistaken for the save.
  * "terrain grid #" lines are only produced once a grid exists, and the ring
    count climbs as the disc fills, so a rising count proves the fill is
    running. ("fill stopped" fires at most once per process, at ring 33 - too
    weak to gate on when the game may already have filled once.)
"""
import ctypes
import re
import subprocess
import sys
import time
from ctypes import wintypes

import numpy as np
from PIL import Image, ImageGrab

user32 = ctypes.WinDLL("user32", use_last_error=True)
try:
    ctypes.WinDLL("shcore").SetProcessDpiAwareness(2)
except Exception:  # noqa: BLE001 - older Windows
    pass

GAME = (r"d:\steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64"
        r"\Subnautica2-Win64-Test.exe")
WORKDIR = GAME.rsplit("\\", 1)[0]
LOG = WORKDIR + r"\logs\loader.log"

# Measured on a 2560x1600 capture of the game window, scaled to whatever the
# window actually is.
CONTINUE_REL = (0.815, 0.409)   # "继续" in the right-hand sidebar
SINGLE_REL = (0.117, 0.519)     # "进行单人游戏" on the left
SAVECARD_REL = (0.621, 0.500)   # the save card in the middle list
ERROR_OK_REL = (0.600, 0.556)   # "确定" on the unclean-exit dialog


def find_window():
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def cb(hwnd, _):
        n = user32.GetWindowTextLengthW(hwnd)
        if n:
            buf = ctypes.create_unicode_buffer(n + 1)
            user32.GetWindowTextW(hwnd, buf, n + 1)
            # "Subnautica 2 ..." exactly: a browser tab with the game's name in
            # its title also matches a substring test, and clicking it drove the
            # whole menu sequence into the wrong window.
            if buf.value.startswith("Subnautica 2") and user32.IsWindowVisible(hwnd):
                found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found


def window_rect():
    wins = find_window()
    if not wins:
        return None
    rect = wintypes.RECT()
    user32.GetWindowRect(wins[0], ctypes.byref(rect))
    return rect.left, rect.top, rect.right, rect.bottom


def shot():
    """Grab the window; return (array, origin) or (None, None)."""
    rect = window_rect()
    if rect is None:
        return None, None
    user32.SetForegroundWindow(find_window()[0])
    time.sleep(0.4)
    img = ImageGrab.grab(bbox=rect, all_screens=True)
    return np.array(img.convert("RGB")), (rect[0], rect[1])


def click_abs(x, y):
    """Move the cursor in steps, then click: the game ignores teleported clicks."""
    user32.SetCursorPos(int(x), int(y))
    time.sleep(0.25)
    user32.mouse_event(0x0002, 0, 0, 0, 0)
    time.sleep(0.12)
    user32.mouse_event(0x0004, 0, 0, 0, 0)
    time.sleep(0.6)


def click_rel(rel, origin, img):
    h, w = img.shape[:2]
    click_abs(origin[0] + rel[0] * w, origin[1] + rel[1] * h)


def is_error_dialog(img):
    """UE shows a modal "might not have exited correctly" box after an unclean
    exit. It sits above the menu and swallows every click, so it has to be
    dismissed before anything else: it is a solid light panel in mid-screen."""
    if img is None:
        return False
    h, w = img.shape[:2]
    panel = img[int(0.27 * h):int(0.55 * h), int(0.36 * w):int(0.62 * w)]
    return (panel.min(axis=2) > 200).mean() > 0.55


def is_continue_screen(img):
    """The continue button is a wide, bright pill low in the frame."""
    if img is None:
        return False
    h, w = img.shape[:2]
    band = img[int(0.72 * h):int(0.78 * h), int(0.44 * w):int(0.56 * w)]
    return (band.min(axis=2) > 90).mean() > 0.15


def in_world():
    """In the saved world, judged from the log only.

    The menu's backdrop is a world of its own: it renders terrain, and it is
    dark, so no pixel test separates it from the save. What does separate them
    is actor count - the backdrop reports actors=517 classes=62, the save
    reports 18900+ actors and 340+ classes. (The old pixel test here answered
    "already in world" eight times while sitting on the title screen.)
    """
    actors = [int(m) for m in re.findall(r"marker scan #\d+: .*?actors=(\d+)", logtail())]
    return bool(actors) and actors[-1] >= 5000


def logtail():
    try:
        with open(LOG, "rb") as f:
            f.seek(0, 2)
            f.seek(max(0, f.tell() - 80000))
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def count(pattern):
    return logtail().count(pattern)


def wait_for(pred, timeout, what):
    end = time.time() + timeout
    while time.time() < end:
        if pred():
            print(f"  ok: {what}")
            return True
        time.sleep(2)
    print(f"  TIMEOUT waiting for {what}")
    return False


def main():
    before_change, before_fill = count("world changed"), count("terrain grid #")
    if window_rect() is None or count("player raw:") < 3:
        print("launching")
        subprocess.Popen([GAME], cwd=WORKDIR)
        time.sleep(25)

    for attempt in range(8):
        if count("world changed") > before_change or in_world():
            break
        img, origin = shot()
        if img is None:
            time.sleep(5)
            continue
        if in_world():
            print(f"  [{attempt}] already in world", flush=True)
        elif is_error_dialog(img):
            click_rel(ERROR_OK_REL, origin, img)
            print(f"  [{attempt}] dismissed unclean-exit dialog", flush=True)
        elif is_continue_screen(img):
            click_rel(CONTINUE_REL, origin, img)
            print(f"  [{attempt}] clicked continue", flush=True)
        else:
            click_rel(SINGLE_REL, origin, img)
            print(f"  [{attempt}] clicked single player", flush=True)
        time.sleep(5)

    if not wait_for(lambda: count("world changed") > before_change or in_world(),
                    480, "save world loaded"):
        print(logtail()[-1500:])
        return 1
    wait_for(lambda: count("terrain grid #") > before_fill, 300, "terrain grid filling")
    print(logtail()[-1500:])
    return 0


if __name__ == "__main__":
    sys.exit(main())
