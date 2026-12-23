"""Random alpha scenes for checking eacp-canvas against CoreGraphics.

usage: MakeHeldOut.py heldout.txt seed
heldout2.txt, which CanvasTests reads, is seed 5524019.
"""
import random
import sys

seed = int(sys.argv[2])
rng = random.Random(seed)
lines = []


def num(v):
    return repr(round(v, 4))


def emit(*words):
    lines.append(" ".join(num(w) if isinstance(w, float) else str(w) for w in words))


def scene(name, w, h):
    emit("scene", name, w, h, "alpha")


def pt(lo, hi):
    return rng.uniform(lo, hi), rng.uniform(lo, hi)


def polygon(n, lo, hi):
    for i in range(n):
        emit("m" if i == 0 else "l", *pt(lo, hi))
    emit("z")


def mixed_path(lo, hi, segments):
    emit("m", *pt(lo, hi))
    for _ in range(segments):
        kind = rng.choice("lqc")
        if kind == "l":
            emit("l", *pt(lo, hi))
        elif kind == "q":
            emit("q", *pt(lo, hi), *pt(lo, hi))
        else:
            emit("c", *pt(lo, hi), *pt(lo, hi), *pt(lo, hi))
    emit("z")


def ellipse(lo, hi):
    x, y = pt(lo, hi - 4)
    emit("ellipse", x, y, rng.uniform(0.5, hi - x), rng.uniform(0.5, hi - y))


def rrect(lo, hi):
    x, y = pt(lo, hi - 6)
    w, h = rng.uniform(2, hi - x), rng.uniform(2, hi - y)
    emit("rrect", x, y, w, h, rng.uniform(0.2, w / 2), rng.uniform(0.2, h / 2))


def rect_path(lo, hi):
    x0, y0 = pt(lo, hi)
    x1, y1 = pt(lo, hi)
    corners = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
    if rng.random() < 0.5:
        corners.reverse()
    start = rng.randrange(4)
    corners = corners[start:] + corners[:start]
    for i, c in enumerate(corners):
        emit("m" if i == 0 else "l", *c)
    emit("z")


for i in range(200):
    size = 24 if i < 100 else 48
    scene(f"held/triangle/{i}", size, size)
    polygon(3, -0.5, size + 0.5)
    emit("fill")

for rule in ("fill", "eofill"):
    for i in range(100):
        scene(f"held/polygon/{rule}/{i}", 32, 32)
        polygon(rng.randint(5, 11), 0.0, 32.0)
        emit(rule)

for i in range(100):
    size = rng.choice((32, 48))
    scene(f"held/mixed/{i}", size, size)
    mixed_path(0.0, float(size), rng.randint(2, 7))
    if rng.random() < 0.3:
        mixed_path(0.0, float(size), rng.randint(2, 5))
    emit(rng.choice(("fill", "eofill")))

for i in range(25):
    scene(f"held/ellipse/{i}", 48, 48)
    ellipse(0.0, 48.0)
    emit("fill")

for i in range(25):
    scene(f"held/roundedRect/{i}", 48, 48)
    rrect(0.0, 48.0)
    emit("fill")

for i in range(30):
    scene(f"held/rect/{i}", 16, 16)
    rect_path(-1.0, 17.0)
    emit("fill")

for i in range(30):
    scene(f"held/fillRect/{i}", 16, 16)
    x, y = pt(-1.0, 12.0)
    emit("fillrect", x, y, rng.uniform(0.01, 6.0), rng.uniform(0.01, 6.0))

for i in range(12):
    scene(f"held/large/{i}", 256, 256)
    kind = i % 4
    if kind == 0:
        polygon(3, -10.0, 266.0)
    elif kind == 1:
        polygon(rng.randint(6, 12), 0.0, 256.0)
    elif kind == 2:
        ellipse(0.0, 256.0)
    else:
        mixed_path(0.0, 256.0, rng.randint(3, 7))
    emit(rng.choice(("fill", "eofill")))

for i in range(30):
    scene(f"held/outside/{i}", 32, 32)
    kind = i % 3
    if kind == 0:
        polygon(3, -40.0, 72.0)
    elif kind == 1:
        polygon(rng.randint(5, 9), -40.0, 72.0)
    else:
        mixed_path(-40.0, 72.0, rng.randint(2, 6))
    emit(rng.choice(("fill", "eofill")))

for i in range(30):
    scene(f"held/clip/{i}", 32, 32)
    for _ in range(rng.randint(1, 2)):
        kind = rng.randrange(4)
        if kind == 0:
            ellipse(0.0, 32.0)
        elif kind == 1:
            polygon(3, 0.0, 32.0)
        elif kind == 2:
            rect_path(0.0, 32.0)
        else:
            polygon(rng.randint(5, 8), 0.0, 32.0)
        emit(rng.choice(("clip", "eoclip")))
    if rng.random() < 0.5:
        mixed_path(0.0, 32.0, rng.randint(2, 5))
    else:
        polygon(rng.randint(3, 7), 0.0, 32.0)
    emit(rng.choice(("fill", "eofill")))

with open(sys.argv[1], "w") as f:
    f.write("\n".join(lines) + "\n")
