"""Colour scenes for checking eacp-canvas's ColorCanvas against CoreGraphics.

usage: MakeColorScenes.py fitted scenes.txt
       MakeColorScenes.py heldout scenes.txt seed

"fitted" writes the sweeps the colour rules were read from (c-fitted1.txt);
"heldout" writes random scenes (c-heldout2.txt is seed 7319). Each held-out
colour scene "hc/<kind>/<i>" has one alpha scene "hcov/<kind>/<i>/<k>" per
fill or glyph, drawing it alone through the same clips, so a test can tell
the pixels whose coverage eacp-canvas matches.
"""
import math
import random
import sys

FONT = "DejaVuSans.ttf"
GLYPHS = (36, 37, 42, 50, 54, 68, 69, 72, 74, 82, 86, 92)
COPY = 17
CLEAR = 16
NORMAL = 0
lines = []


def num(v):
    return repr(v) if isinstance(v, float) else str(v)


def emit(*words):
    lines.append(" ".join(num(w) for w in words))


def scene(name, w, h, kind):
    emit("scene", name, w, h, kind)


def outlines():
    scene("text", 1, 1, "alpha")
    emit("font", FONT, 2048)
    for glyph in GLYPHS:
        emit("glyphinfo", f"outline/{glyph}", glyph)
    emit("zoneinfo", f"zones/{FONT}")


class Picker:
    def __init__(self, seed):
        self.rng = random.Random(seed)

    def part(self):
        """A colour part: often a whole n/255, sometimes 0 or 1, else any."""
        k = self.rng.random()
        if k < 0.3:
            return self.rng.randrange(256) / 255
        if k < 0.4:
            return self.rng.choice([0.0, 1.0])
        return self.rng.random()

    def colour(self, opaque_share=0.3):
        c = [self.part() for _ in range(4)]
        if self.rng.random() < opaque_share:
            c[3] = 1.0
        return c


def cells(width, height, count):
    return [(i % width, i // width) for i in range(count)]


def fitted():
    pick = Picker(4242)
    size = 64
    ramp = [i / 4080 for i in range(size * size)]
    outlines()

    def ramp_scene(name, colours, kind="rgba"):
        scene(name, size, size, kind)
        emit("blend", COPY)
        for (x, y), c in zip(cells(size, size, len(colours)), colours):
            emit("fillcolor", *c), emit("fillrect", x, y, 1, 1)

    ramp_scene("color/convert/gray", [(v, v, v, 1.0) for v in ramp])
    ramp_scene("color/convert/alpha", [(1.0, 1.0, 1.0, v) for v in ramp])
    ramp_scene("color/convert/opaque", [(v, v, v, 1.0) for v in ramp], "opaque")
    for k in range(8):
        a = k / 7 if k % 2 else (k * 36 + 0.5) / 255
        ramp_scene(f"color/convert/premultiply/{k}",
                   [(v, v * 0.5, 1 - v, a) for v in ramp])
    ramp_scene("color/convert/clamp",
               [(v * 3 - 1, 2 - v * 3, v, v * 3 - 1) for v in ramp])
    ties = []
    for k in range(255):
        for a in (1.0, 0.5, 0.25, 0.2):
            c = (k + 0.5) / 255 / a
            if c <= 1:
                ties += [(c, c, c, a), (c + 1e-12, c, c, a), (c - 1e-9, c, c, a)]
    ramp_scene("color/convert/ties", ties[:size * size])
    global_alphas = []
    for k in range(255):
        for g in (0.5, 0.1, 0.3, 0.7):
            a = (k + 0.5) / 255 / g
            if a <= 1:
                global_alphas.append((1.0, a, g))
    scene("color/convert/globalAlpha", size, size, "rgba")
    for (x, y), (c, a, g) in zip(cells(size, size, size * size), global_alphas):
        emit("alpha", g), emit("fillcolor", c, c, c, a)
        emit("fillrect", x, y, 1, 1)

    def pixel_scenes(name, kind, make, count=size * size):
        scene(name, size, size, kind)
        for x, y in cells(size, size, count):
            for words in make(x, y):
                emit(*words)

    def over(opaque_src, opaque_dst, zero_src=False):
        def make(x, y):
            src, dst = pick.colour(), pick.colour()
            if opaque_src:
                src[3] = 1.0
            if zero_src:
                src[3] = 0.0
            if opaque_dst:
                dst[3] = 1.0
            return [("blend", COPY), ("fillcolor", *dst), ("fillrect", x, y, 1, 1),
                    ("blend", NORMAL), ("fillcolor", *src), ("fillrect", x, y, 1, 1)]
        return make

    for kind in ("rgba", "opaque"):
        pixel_scenes(f"color/over/random/{kind}", kind, over(False, False))
    pixel_scenes("color/over/opaqueDestination", "rgba", over(False, True))
    pixel_scenes("color/over/opaqueSource", "rgba", over(True, False))
    pixel_scenes("color/over/zeroSource", "rgba", over(False, False, True))

    def covered(shape, mode=NORMAL):
        def make(x, y):
            dst = pick.colour(0.5)
            src = pick.colour(0.4)
            h = pick.rng.choice([1.0, pick.rng.random()])
            if shape == "box":
                geometry = [("rect", x, y, 1, h), ("fill",)]
            elif shape == "fillrect":
                geometry = [("fillrect", x, y, 1, h)]
            else:
                r = pick.rng.random
                geometry = [("m", x, y), ("l", x + 1, y + r()),
                            ("l", x + r(), y + 1), ("z",), ("fill",)]
            return [("blend", COPY), ("fillcolor", *dst), ("fillrect", x, y, 1, 1),
                    ("blend", mode), ("fillcolor", *src)] + geometry
        return make

    for kind in ("rgba", "opaque"):
        for shape in ("box", "fillrect", "triangle"):
            pixel_scenes(f"color/coverage/{shape}/{kind}", kind, covered(shape))
        pixel_scenes(f"color/copy/{kind}", kind, covered("fillrect", COPY))
        pixel_scenes(f"color/clear/{kind}", kind, covered("fillrect", CLEAR))

    def global_alpha(shape):
        def make(x, y):
            g = pick.part() if pick.rng.random() < 0.7 else pick.rng.random()
            steps = covered(shape)(x, y)
            return steps[:5] + [("alpha", g)] + steps[5:] + [("alpha", 1.0)]
        return make

    for kind in ("rgba", "opaque"):
        for shape in ("box", "fillrect"):
            pixel_scenes(f"color/globalAlpha/{shape}/{kind}", kind,
                         global_alpha(shape))

    def clipped(clip_shape, fill_shape):
        def make(x, y):
            dst, src = pick.colour(0.5), pick.colour(0.3)
            hc = pick.rng.choice([1.0, pick.rng.random()])
            hf = pick.rng.choice([1.0, pick.rng.random()])
            if clip_shape == "rect":
                clip = [("rect", x, y, 1, hc)]
            else:
                clip = [("ellipse", x - 0.5, y - 0.5, 1 + hc, 1 + hc)]
            if fill_shape == "fillrect":
                fill = [("fillrect", x, y + 1 - hf, 1, hf)]
            else:
                fill = [("rect", x, y + 1 - hf, 1, hf), ("fill",)]
            return ([("blend", COPY), ("fillcolor", *dst), ("fillrect", x, y, 1, 1),
                     ("blend", NORMAL), ("fillcolor", *src), ("save",)]
                    + clip + [("clip",)] + fill + [("restore",)])
        return make

    for clip_shape in ("rect", "ellipse"):
        for fill_shape in ("box", "fillrect"):
            pixel_scenes(f"color/clip/{clip_shape}/{fill_shape}", "rgba",
                         clipped(clip_shape, fill_shape))

    spans = [(n, x0) for n in range(1, 41) for x0 in range(16)]
    for kind in ("rgba", "opaque"):
        for route in ("box", "fillrect"):
            for chunk in range(0, len(spans), size):
                scene(f"color/span/{route}/{kind}/{chunk // size}", size, size,
                      kind)
                emit("blend", COPY)
                for x, y in cells(size, size, size * size):
                    emit("fillcolor", *pick.colour(0.5)), emit("fillrect", x, y, 1, 1)
                emit("blend", NORMAL)
                for row, (n, x0) in enumerate(spans[chunk:chunk + size]):
                    h = pick.rng.choice([1.0, pick.rng.random()])
                    emit("fillcolor", *pick.colour(0.5))
                    if route == "box":
                        emit("rect", x0, row, n, h), emit("fill")
                    else:
                        emit("fillrect", x0, row, n, h)

    for size_px in (9, 13, 17, 24, 40):
        cell = math.ceil(size_px * 1.4) + 2
        width, height = cell * len(GLYPHS), math.ceil(size_px * 1.6) + 4
        for smooth in (0, 1):
            for kind in ("rgba", "opaque"):
                for opaque in (1, 0):
                    scene(f"color/glyphs/{size_px}/{smooth}/{kind}/{opaque}",
                          width, height, kind)
                    emit("blend", COPY)
                    for y in range(0, height, 2):
                        for x in range(0, width, 3):
                            emit("fillcolor", *pick.colour(0.5))
                            emit("fillrect", x, y, 3, 2)
                    emit("blend", NORMAL)
                    emit("font", FONT, size_px), emit("smooth", smooth)
                    emit("subpixel", 1)
                    ink = pick.colour(1.0 if opaque else 0.0)
                    emit("fillcolor", *ink)
                    for i, glyph in enumerate(GLYPHS):
                        emit("glyph", glyph, i * cell + 2 + pick.rng.random(),
                             math.ceil(size_px * 0.4) + 1)

    for kind in ("rgba", "opaque"):
        scene(f"color/fresh/{kind}", 16, 4, kind)
        emit("fillcolor", 0.8, 0.4, 0.2, 0.5), emit("fillrect", 0, 0, 16, 1)
        emit("rect", 0, 1, 16, 0.6), emit("fill")
        emit("fillcolor", 0.8, 0.4, 0.2, 1.0), emit("rect", 0, 2, 16, 0.6)
        emit("fill")
        emit("blend", COPY), emit("fillcolor", 0.8, 0.4, 0.2, 0.5)
        emit("rect", 0, 3, 16, 0.6), emit("fill")


def heldout(seed):
    pick = Picker(seed)
    rng = pick.rng
    outlines()
    size = 48

    def box():
        x, y = rng.uniform(-4, size - 4), rng.uniform(-4, size - 4)
        if rng.random() < 0.4:
            x, y = round(x), round(y)
        return x, y, rng.uniform(0.3, 30), rng.uniform(0.3, 30)

    def point():
        return rng.uniform(-2, size + 2), rng.uniform(-2, size + 2)

    def fill_steps(kind):
        """The path and paint words of one fill of this kind."""
        if kind == "box":
            return [("rect", *box()), ("fill",)]
        if kind == "fillrect":
            return [("fillrect", *box())]
        if kind == "triangle":
            return [("m", *point()), ("l", *point()), ("l", *point()), ("z",),
                    (rng.choice(["fill", "eofill"]),)]
        if kind == "curve":
            if rng.random() < 0.5:
                return [("ellipse", *box()), ("fill",)]
            return [("m", *point()), ("c", *point(), *point(), *point()),
                    ("q", *point(), *point()), ("z",), ("fill",)]
        size_px = rng.choice([9, 12, 13, 15, 17, 20, 26, 33])
        steps = [("font", FONT, size_px), ("smooth", rng.choice([0, 1])),
                 ("subpixel", 1)]
        for _ in range(rng.randint(1, 4)):
            steps.append(("glyph", rng.choice(GLYPHS),
                          rng.uniform(0, size - size_px), rng.uniform(2, size - size_px)))
        return steps

    def clip_steps():
        if rng.random() < 0.6:
            return [("rect", *box()), ("clip",)]
        return [("ellipse", *box()), ("clip",)]

    kinds = {"boxes": ["box", "fillrect"], "triangles": ["triangle"],
             "curves": ["curve"], "glyphs": ["glyph"],
             "mixed": ["box", "fillrect", "triangle", "curve", "glyph"]}
    for kind, fills in kinds.items():
        for clipped in (False, True):
            for i in range(24):
                fmt = rng.choice(["rgba", "opaque"])
                name = f"{kind}{'/clipped' if clipped else ''}/{i}"
                plan = []
                background = pick.colour(0.5 if fmt == "rgba" else 1.0)
                clips = clip_steps() + (clip_steps() if rng.random() < 0.3 else [])
                for _ in range(rng.randint(2, 6)):
                    plan.append((pick.colour(0.35),
                                 rng.choice([1.0, 1.0, pick.part()]),
                                 fill_steps(rng.choice(fills))))

                scene(f"hc/{name}", size, size, fmt)
                if rng.random() < 0.7:
                    emit("fillcolor", *background), emit("fillrect", 0, 0, size, size)
                if clipped:
                    for words in clips:
                        emit(*words)
                for colour, global_alpha, steps in plan:
                    emit("fillcolor", *colour), emit("alpha", global_alpha)
                    for words in steps:
                        emit(*words)

                paints = []
                for colour, _, steps in plan:
                    setup = [w for w in steps if w[0] != "glyph"]
                    glyphs = [w for w in steps if w[0] == "glyph"]
                    for one in ([[g] for g in glyphs] if glyphs else [[]]):
                        paints.append((colour, setup + one))

                for k, (colour, steps) in enumerate(paints):
                    scene(f"hcov/{name}/{k}", size, size, "alpha")
                    if clipped:
                        for words in clips:
                            emit(*words)
                    emit("fillcolor", *colour[:3], 1.0)
                    for words in steps:
                        emit(*words)


if __name__ == "__main__":
    if sys.argv[1] == "fitted":
        fitted()
    else:
        heldout(int(sys.argv[3]))
    emit("scene", "end", 1, 1, "alpha")
    open(sys.argv[2], "w").write("\n".join(lines) + "\n")
