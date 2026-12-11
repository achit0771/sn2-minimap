"""Turn the camera by a given number of degrees and save a screenshot.

    look.py 90 shot.png

Mouse look is the one input path where relative motion IS the input: the game
reads raw deltas, and mouse_event(MOUSEEVENTF_MOVE) writes to that same stream,
so unlike clicking this needs no closed loop. Degrees-per-pixel is measured,
not assumed: `tools/measure_north.py` established the scale on this build, and
the constant below is that number. Override with --scale when the sensitivity
setting in game changes.
"""
import ctypes
import os
import sys
import time

user32 = ctypes.windll.user32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

MOUSEEVENTF_MOVE = 0x0001

# Pixels of horizontal mouse travel per degree of yaw. Subnautica 2 ships at
# default sensitivity; measured by turning until the compass read a known
# heading (see tools/measure_north.py).
PIXELS_PER_DEGREE = 5.6


def move(dx, dy):
    user32.mouse_event(MOUSEEVENTF_MOVE, int(dx), int(dy), 0, 0)


def turn(degrees, scale=PIXELS_PER_DEGREE):
    """Turn in small steps - one big jump gets clamped by the engine."""
    remaining = degrees * scale
    step = 40.0 if remaining > 0 else -40.0
    while abs(remaining) > 0.5:
        delta = step if abs(remaining) > abs(step) else remaining
        move(delta, 0)
        remaining -= delta
        time.sleep(0.01)
    time.sleep(0.15)


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: look.py <degrees> [out.png] [--scale N]")
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    degrees = float(args[0])
    out = args[1] if len(args) > 1 else None
    scale = PIXELS_PER_DEGREE
    for i, a in enumerate(sys.argv):
        if a == "--scale":
            scale = float(sys.argv[i + 1])

    turn(degrees, scale)
    if out:
        # capture_window.py is a script, not an importable grab(); run it and
        # rename the full-screen file it leaves behind.
        import shutil
        import subprocess
        here = os.path.dirname(os.path.abspath(__file__))
        subprocess.run([sys.executable, os.path.join(here, "capture_window.py")],
                       check=True, stdout=subprocess.DEVNULL)
        shutil.move(os.path.join(here, "capture_full.png"), out)
        print(f"turned {degrees:+.0f} deg -> {out}")


if __name__ == "__main__":
    main()
