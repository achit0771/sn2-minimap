"""Does a drag that starts on the disc stay out of the camera, and does an
off-disc drag still turn it?

Both halves are needed. "On-disc drag did not turn the camera" alone is worth
nothing: a frozen camera, a lost mouse capture, an unfocused window and a
working gate all produce delta 0.00.

So this test earns its verdict in three steps:

  1. WAKE      - focus the game, then click once and jiggle until the heading
                 actually moves. That proves look input is live. UE stops
                 feeding look deltas to the player controller after the window
                 loses activation and does not resume on its own; a click
                 re-acquires it. Every "the gate is stuck" reading so far was
                 this, not the gate.
  2. ON-DISC   - drag from the disc centre; expect no camera movement.
  3. OFF-DISC  - drag from empty screen; expect movement.

Step 3 is the control for step 2. If step 3 also reads 0.00 the run is
reported as INCONCLUSIVE, never as a pass.

Corroboration: the module reads AController+0x37a straight out of the process
- that byte is the counter AController::SetIgnoreLookInput increments - so a
PASS shows the gate was on rather than the camera being deaf by accident. The
read is best-effort: without a live process or a log line the test still runs,
it just cannot show that column.

Run it with the game in a world, the map visible, and the disc where the mod
puts it at 2560x1600: centre (2384,176), radius 160.
"""
import ctypes
import os
import re
import sys
import time
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

from _click import glide_to  # noqa: E402  (also sets DPI awareness)
from _focus import focus_game  # noqa: E402
from gamepaths import game_dir  # noqa: E402

user32 = ctypes.windll.user32
kernel32 = ctypes.windll.kernel32

MOUSEEVENTF_MOVE = 0x0001
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004

LOG = os.path.join(game_dir(), "logs", "loader.log")
HEADING = re.compile(r"player raw: X=.*?heading=(-?[\d.]+) deg")
CONTROLLER = re.compile(r"local player controller = ([0-9a-fA-F]+)")

DISC = (2384, 176)      # disc centre, 2560x1600
CONTROL = (900, 1000)   # empty screen, far from the disc and from the readout
OFF_IGNORE = 0x37A      # AController+0x37a, the ignore-look counter


# --- reading the game's own numbers -----------------------------------------

def last_heading():
    """Newest `player raw:` heading from the loader log, or None."""
    try:
        with open(LOG, "rb") as f:
            f.seek(0, os.SEEK_END)
            size = f.tell()
            f.seek(max(0, size - 8192))
            tail = f.read().decode("utf-8", "replace")
    except OSError:
        return None
    found = HEADING.findall(tail)
    return float(found[-1]) if found else None


def delta(before, after):
    """Signed shortest-angle difference in degrees, or None if unreadable."""
    if before is None or after is None:
        return None
    return (after - before + 180.0) % 360.0 - 180.0


def game_pid(exe="Subnautica2-Win64-Test.exe"):
    """PID of the running game, via a toolhelp snapshot (no psutil here)."""
    TH32CS_SNAPPROCESS = 0x00000002

    class PROCESSENTRY32(ctypes.Structure):
        _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                    ("th32ProcessID", wintypes.DWORD), ("th32DefaultHeapID", ctypes.c_void_p),
                    ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                    ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", ctypes.c_long),
                    ("dwFlags", wintypes.DWORD), ("szExeFile", ctypes.c_char * 260)]

    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snap in (0, ctypes.c_void_p(-1).value):
        return None
    try:
        entry = PROCESSENTRY32()
        entry.dwSize = ctypes.sizeof(entry)
        if not kernel32.Process32First(snap, ctypes.byref(entry)):
            return None
        while True:
            if entry.szExeFile.decode("mbcs", "replace").lower().startswith(exe.split(".")[0].lower()):
                return entry.th32ProcessID
            if not kernel32.Process32Next(snap, ctypes.byref(entry)):
                return None
    finally:
        kernel32.CloseHandle(snap)


class Memory:
    """Read bytes out of the game process. Everything here is best-effort."""

    def __init__(self):
        self.handle = None
        pid = game_pid()
        if pid is None:
            return
        kernel32.OpenProcess.restype = wintypes.HANDLE
        self.handle = kernel32.OpenProcess(0x0010 | 0x0400, False, pid)  # VM_READ | QUERY
        self.controller = None
        try:
            with open(LOG, "rb") as f:
                text = f.read().decode("utf-8", "replace")
            hits = CONTROLLER.findall(text)
            if hits:
                self.controller = int(hits[-1], 16)
        except OSError:
            pass

    def byte(self, addr):
        if not self.handle or not addr:
            return None
        buf = ctypes.create_string_buffer(1)
        got = ctypes.c_size_t(0)
        ok = kernel32.ReadProcessMemory(self.handle, ctypes.c_void_p(addr), buf, 1,
                                        ctypes.byref(got))
        return buf.raw[0] if ok else None

    def ignore_look(self):
        """The gate's own counter, or None when it cannot be read."""
        if self.controller is None:
            return None
        return self.byte(self.controller + OFF_IGNORE)

    def close(self):
        if self.handle:
            kernel32.CloseHandle(self.handle)
            self.handle = None


# --- input ------------------------------------------------------------------

def send(dx, dy, flags):
    """SendInput, unlike mouse_event, is not merged with other threads' input."""
    class MOUSEINPUT(ctypes.Structure):
        _fields_ = [("dx", wintypes.LONG), ("dy", wintypes.LONG),
                    ("mouseData", wintypes.DWORD), ("dwFlags", wintypes.DWORD),
                    ("time", wintypes.DWORD), ("dwExtraInfo", ctypes.c_void_p)]

    class INPUT(ctypes.Structure):
        class _U(ctypes.Union):
            _fields_ = [("mi", MOUSEINPUT), ("pad", ctypes.c_byte * 32)]
        _anonymous_ = ("u",)
        _fields_ = [("type", wintypes.DWORD), ("u", _U)]

    item = INPUT()
    item.type = 0  # INPUT_MOUSE
    item.u.mi = MOUSEINPUT(dx, dy, 0, flags, 0, None)
    user32.SendInput(1, ctypes.byref(item), ctypes.sizeof(INPUT))


def settle(timeout=12.0):
    """Wait until the heading stops changing, and return it.

    glide_to moves the cursor with relative deltas, which the game reads as
    mouse look: arriving at the disc turns the camera. The log prints a
    `player raw:` line only every ~2 s, so a reading taken right after the
    glide is stale and the next one absorbs the glide's own turn - which reads
    exactly like a leak through the gate. Wait for two identical samples.
    """
    deadline = time.time() + timeout
    previous = last_heading()
    while time.time() < deadline:
        time.sleep(2.2)
        current = last_heading()
        if current is not None and previous is not None and abs(current - previous) < 0.05:
            return current
        previous = current
    return previous


def drag(x, y, steps=6, step_px=12, mem=None):
    """Press at (x,y), walk right, release. Returns (before, after, counter)."""
    glide_to(x, y)
    time.sleep(0.4)
    before = settle()
    send(0, 0, MOUSEEVENTF_LEFTDOWN)
    time.sleep(0.12)
    counter = None
    for i in range(steps):
        send(step_px, 0, MOUSEEVENTF_MOVE)
        time.sleep(0.05)
        if mem is not None and i == 2:
            counter = mem.ignore_look()
    time.sleep(0.15)
    send(0, 0, MOUSEEVENTF_LEFTUP)
    time.sleep(1.6)
    return before, settle(), counter


def wake(mem, attempts=4):
    """Make the camera turn again, and prove it. Returns True when it moved.

    A click is what re-acquires look input. The click itself is allowed to have
    any in-game effect: it is a single left click on deep water, chosen because
    a lost capture is otherwise indistinguishable from a working gate.
    """
    for attempt in range(1, attempts + 1):
        glide_to(*CONTROL)
        time.sleep(0.3)
        before = last_heading()
        send(0, 0, MOUSEEVENTF_LEFTDOWN)
        time.sleep(0.1)
        send(0, 0, MOUSEEVENTF_LEFTUP)
        time.sleep(0.4)
        for _ in range(8):
            send(16, 0, MOUSEEVENTF_MOVE)
            time.sleep(0.04)
        time.sleep(1.2)
        moved = delta(before, last_heading())
        print("wake %d: heading moved %s deg, ignore counter %s"
              % (attempt, "?" if moved is None else "%+.1f" % moved, mem.ignore_look()))
        if moved is not None and abs(moved) >= 1.0:
            return True
        time.sleep(1.0)
    return False


def main():
    if not focus_game():
        print("INCONCLUSIVE: the game is not in the foreground")
        return 2

    mem = Memory()
    try:
        if mem.ignore_look() is None:
            print("note: cannot read AController+0x37a; the gate column will be blank")

        if not wake(mem):
            print("INCONCLUSIVE: look input is dead even off the disc, so nothing "
                  "here can distinguish the gate from a dead camera")
            return 2

        # Bring the cursor back off the disc so the measured drag starts clean.
        glide_to(*CONTROL)
        time.sleep(0.5)

        print("\n-- drag on the disc --")
        b1, a1, c1 = drag(*DISC, mem=mem)
        d1 = delta(b1, a1)
        print("heading %s -> %s   delta %s   ignore counter %s"
              % (b1, a1, "?" if d1 is None else "%+.2f" % d1, c1))

        print("\n-- drag off the disc (control) --")
        time.sleep(0.5)
        b2, a2, c2 = drag(*CONTROL, mem=mem)
        d2 = delta(b2, a2)
        print("heading %s -> %s   delta %s   ignore counter %s"
              % (b2, a2, "?" if d2 is None else "%+.2f" % d2, c2))

        if d1 is None or d2 is None:
            print("\nINCONCLUSIVE: no player raw line in the log")
            return 2

        print()
        if abs(d2) < 1.0:
            print("INCONCLUSIVE: the control drag did not turn the camera either, "
                  "so the on-disc reading proves nothing")
            return 2
        if abs(d1) >= 1.0:
            print("FAIL: the on-disc drag turned the camera %.1f deg (control %.1f)"
                  % (d1, d2))
            return 1

        gate = "" if c1 is None else (" with the gate engaged (counter %d)" % c1)
        print("PASS: on-disc drag %.2f deg vs control %.1f deg%s"
              % (d1, d2, gate))
        return 0
    finally:
        mem.close()


if __name__ == "__main__":
    sys.exit(main())
