"""Reproduces the on-screen north-marker error of the shipped build.

Background: worldToDisc() had its screen axes transposed (see NOTES.md). The
transposed map is a mirror, not a rotation, so the visible error is NOT a
constant offset - it ranges from 0 to 180 degrees depending on where the player
faces, and is exactly zero at two headings. That is why eyeballing one heading
proved nothing.

Run:  python tools/table_error.py
"""
import math

MIRROR_AXIS_DEG = 45.0


def _old(dx, dy, h):
    """The shipped (buggy) transform: ahead->screen X, right->screen Y."""
    c, s = math.cos(-h), math.sin(-h)
    return dx * c - dy * s, -(dx * s + dy * c)


def _new(dx, dy, h):
    """The fixed transform: right->screen X, ahead->screen -Y."""
    c, s = math.cos(h), math.sin(h)
    return -dx * s + dy * c, -(dx * c + dy * s)


def _bearing(v):
    """Degrees clockwise from straight up: what the player reads off the disc."""
    return math.degrees(math.atan2(v[0], -v[1])) % 360.0


def _angdiff(a, b):
    d = abs(a - b) % 360.0
    return min(d, 360.0 - d)


def main():
    print("compass | shipped | correct | error")
    print("--------+---------+---------+------")
    worst = (0.0, None)
    exact = []
    for compass in range(0, 360, 15):
        h = math.radians(compass - 90.0)
        # Shipped build drew north as +Y, the fixed build uses the measured -Y.
        got = _bearing(_old(0.0, 1.0, h))
        want = _bearing(_new(0.0, -1.0, h))
        err = _angdiff(got, want)
        if err < 0.05:
            exact.append(compass)
        if err > worst[0]:
            worst = (err, compass)
        print("%7d | %7.1f | %7.1f | %5.1f" % (compass, got, want, err))

    print()
    print("exactly correct at compass: %s" % exact)
    print("mirror axis (correct by construction): %g / %g" % (MIRROR_AXIS_DEG, MIRROR_AXIS_DEG + 180))
    print("worst error %.1f deg at compass %d" % worst)
    print()
    print("Note: the mirror axis explains the two exact hits - a reflection about")
    print("45 deg leaves points on that axis fixed, so those headings look right.")


if __name__ == "__main__":
    main()
