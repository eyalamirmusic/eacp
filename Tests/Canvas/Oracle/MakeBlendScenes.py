"""Blend mode scenes for checking eacp-canvas's ColorCanvas against CoreGraphics.

usage: MakeBlendScenes.py probe scenes.txt seed [first last]
       MakeBlendScenes.py heldout scenes.txt seed [first last]

The CGBlendModes from first to last are drawn, 18 to 27 by default.

Each colour scene "<root>/<mode>/<kind>/..." has one alpha scene
"<root>cov/<mode>/<kind>/.../<k>" per paint, drawing its coverage alone. "probe"
(root "bp") has one paint per pixel or scene; "heldout" (root "hb") draws one
to three overlapping paints over a random background.
"""
import random
import sys

FONT = "DejaVuSans.ttf"
GLYPHS = (36, 37, 42, 50, 54, 68, 69, 72, 74, 82, 86, 92)
COPY = 17
MODES = range(18, 28)
FORMATS = ("rgba", "opaque")
lines = []


def num(v):
    return repr(v) if isinstance(v, float) else str(v)


def emit(*words):
    lines.append(" ".join(num(w) for w in words))


def emit_all(steps):
    for words in steps:
        emit(*words)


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

    def height(self):
        return self.rng.choice([1.0, self.rng.random(), self.rng.random()])


def background(pick, width, height, cell_width, cell_height):
    emit("blend", COPY)
    for y in range(0, height, cell_height):
        for x in range(0, width, cell_width):
            emit("fillcolor", *pick.colour(0.3))
            emit("fillrect", x, y, cell_width, cell_height)


def coverage_scene(name, width, height, paints):
    scene(name, width, height, "alpha")
    for colour, steps in paints:
        emit("fillcolor", *colour[:3], 1.0)
        emit_all(steps)


def pixel_scene(pick, mode, name, fmt, steps_at, alphas=False, size=32):
    """One paint, of its own colour, over each pixel's own destination."""
    scene(f"bp/{mode}/{name}/{fmt}", size, size, fmt)
    background(pick, size, size, 1, 1)
    emit("blend", mode)
    paints = []
    for y in range(size):
        for x in range(size):
            colour, steps = pick.colour(), steps_at(x, y)
            emit("fillcolor", *colour)
            if alphas:
                emit("alpha", pick.part())
            emit_all(steps)
            paints.append((colour, steps))
    coverage_scene(f"bpcov/{mode}/{name}/{fmt}/0", size, size, paints)


def probe(seed):
    pick = Picker(seed)
    rng = pick.rng
    outlines()

    def full(x, y):
        return [("fillrect", x, y, 1, 1)]

    def fillrect(x, y):
        return [("fillrect", x, y, 1, pick.height())]

    def box(x, y):
        return [("rect", x, y, 1, pick.height()), ("fill",)]

    def triangle(x, y):
        return [("m", x, y), ("l", x + 1, y + rng.random()),
                ("l", x + rng.random(), y + 1), ("z",), ("fill",)]

    def clipped(clip):
        def steps(x, y):
            height = pick.height()
            return ([("save",)] + clip(x, y)
                    + [("clip",), ("fillrect", x, y + 1 - height, 1, height),
                       ("restore",)])
        return steps

    def rect_clip(x, y):
        return [("rect", x, y, 1, pick.height())]

    def ellipse_clip(x, y):
        side = 1 + rng.random()
        return [("ellipse", x - 0.5, y - 0.5, side, side)]

    for mode in MODES:
        for fmt in FORMATS:
            pixel_scene(pick, mode, "full", fmt, full)
            pixel_scene(pick, mode, "alpha", fmt, full, True)
            pixel_scene(pick, mode, "fillrect", fmt, fillrect)
            pixel_scene(pick, mode, "box", fmt, box)
            pixel_scene(pick, mode, "triangle", fmt, triangle)
            pixel_scene(pick, mode, "alphaFillrect", fmt, fillrect, True)
            pixel_scene(pick, mode, "clipRect", fmt, clipped(rect_clip))
            pixel_scene(pick, mode, "clipEllipse", fmt, clipped(ellipse_clip))

            for route in ("fillrect", "box"):
                name = f"span/{route}/{fmt}"
                scene(f"bp/{mode}/{name}", 64, 32, fmt)
                background(pick, 64, 32, 1, 1)
                emit("blend", mode)
                paints = []
                for y in range(32):
                    colour = pick.colour(0.4)
                    rect = (rng.randrange(16), y, rng.randint(1, 48),
                            pick.height())
                    steps = [("fillrect", *rect)] if route == "fillrect" \
                        else [("rect", *rect), ("fill",)]
                    emit("fillcolor", *colour), emit_all(steps)
                    paints.append((colour, steps))
                coverage_scene(f"bpcov/{mode}/{name}/0", 64, 32, paints)

            for part in range(4):
                shapes = {
                    "triangle": [("m", 5.3, 7.1), ("l", 58.2, 20.4),
                                 ("l", 22.7, 57.9), ("z",), ("fill",)],
                    "ellipse": [("ellipse", 9.4, 6.2, 47.3, 51.8), ("fill",)],
                    "clipped": [("save",), ("ellipse", 9.4, 6.2, 47.3, 51.8),
                                ("clip",), ("fillrect", 0, 0, 64, 40.5),
                                ("restore",)],
                    "glyphs": [("font", FONT, 40), ("smooth", part % 2),
                               ("subpixel", 1), ("glyph", 36, 4.3, 14),
                               ("glyph", 72, 33.6, 14)],
                }
                for shape, steps in shapes.items():
                    name = f"shape/{shape}/{fmt}/{part}"
                    colour = pick.colour(0.0)
                    colour[3] = 1.0 if part < 2 else colour[3]
                    scene(f"bp/{mode}/{name}", 64, 64, fmt)
                    background(pick, 64, 64, 4, 4)
                    emit("blend", mode), emit("fillcolor", *colour)
                    emit_all(steps)
                    coverage_scene(f"bpcov/{mode}/{name}/0", 64, 64,
                                   [(colour, steps)])


def gradient_scenes(root, pick, count):
    """Linear and radial gradients, half of them under a clip."""
    rng = pick.rng
    for mode in MODES:
        for fmt in FORMATS:
            for i in range(count):
                scene(f"{root}/{mode}/{fmt}/{i}", 64, 64, fmt)
                background(pick, 64, 64, 4, 4)
                emit("blend", mode)
                emit("alpha", rng.choice([1.0, pick.part()]))
                if i % 4 >= 2:
                    emit("ellipse", rng.uniform(-5, 15), rng.uniform(-5, 15),
                         rng.uniform(30, 60), rng.uniform(30, 60))
                    emit("clip")
                stops = [2, 0, *pick.colour(0.5), 1, *pick.colour(0.5)]
                options = rng.randrange(4)
                if i % 2 == 0:
                    emit("linear", rng.uniform(0, 20), rng.uniform(0, 20),
                         rng.uniform(40, 64), rng.uniform(40, 64), options, *stops)
                else:
                    centre = (rng.uniform(20, 44), rng.uniform(20, 44))
                    emit("radial", *centre, 0, *centre, rng.uniform(15, 50),
                         options, *stops)


def heldout(seed):
    pick = Picker(seed)
    rng = pick.rng
    size = 48
    outlines()

    def rect():
        x, y = rng.uniform(-4, size - 8), rng.uniform(-4, size - 8)
        if rng.random() < 0.4:
            x, y = round(x), round(y)
        return x, y, rng.uniform(1, 36), rng.uniform(1, 36)

    def point():
        return rng.uniform(-2, size + 2), rng.uniform(-2, size + 2)

    def paint(kind):
        if kind == "boxes":
            return [("fillrect", *rect())] if rng.random() < 0.5 \
                else [("rect", *rect()), ("fill",)]
        if kind == "curves":
            if rng.random() < 0.5:
                return [("ellipse", *rect()), ("fill",)]
            return [("m", *point()), ("l", *point()), ("c", *point(), *point(),
                    *point()), ("z",), (rng.choice(["fill", "eofill"]),)]
        size_px = rng.choice([13, 17, 26, 33, 41])
        return [("font", FONT, size_px), ("smooth", rng.choice([0, 1])),
                ("subpixel", 1),
                ("glyph", rng.choice(GLYPHS), rng.uniform(0, size - size_px),
                 rng.uniform(4, size - size_px))]

    def clip():
        return [(rng.choice(["rect", "ellipse"]), *rect()), ("clip",)]

    for mode in MODES:
        for kind in ("boxes", "curves", "glyphs"):
            for i in range(24):
                name = f"{mode}/{kind}/{i}"
                fmt = FORMATS[i % 2]
                clips = clip() if i % 3 == 2 else []
                paints = [(pick.colour(0.35), paint(kind))
                          for _ in range(rng.randint(1, 3))]
                scene(f"hb/{name}", size, size, fmt)
                background(pick, size, size, *rng.choice([(2, 2), (3, 2), (12, 8)]))
                emit("blend", mode)
                emit_all(clips)
                for colour, steps in paints:
                    emit("fillcolor", *colour)
                    emit("alpha", rng.choice([1.0, 1.0, pick.part()]))
                    emit_all(steps)
                for k, one in enumerate(paints):
                    scene(f"hbcov/{name}/{k}", size, size, "alpha")
                    emit_all(clips)
                    emit("fillcolor", *one[0][:3], 1.0), emit_all(one[1])


if __name__ == "__main__":
    seed = int(sys.argv[3])
    if len(sys.argv) > 5:
        MODES = range(int(sys.argv[4]), int(sys.argv[5]) + 1)
    if sys.argv[1] == "probe":
        probe(seed)
        gradient_scenes("bpgradient", Picker(seed + 1), 8)
    else:
        heldout(seed)
        gradient_scenes("hbgradient", Picker(seed + 1), 8)
    with open(sys.argv[2], "w", encoding="utf-8") as out:
        out.write("\n".join(lines) + "\n")
