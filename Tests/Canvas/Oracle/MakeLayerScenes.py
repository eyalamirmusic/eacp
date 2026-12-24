"""Transparency layer scenes for checking eacp-canvas's ColorCanvas against
CoreGraphics.

usage: MakeLayerScenes.py probe scenes.txt seed
       MakeLayerScenes.py heldout scenes.txt seed

"probe" (root "lp") draws one layer whose every pixel has its own colour, per
CGBlendMode, bitmap format, global alpha and clip. "heldout" (root "lh") draws
random fills and glyphs in up to three nested layers under clips, with state
saved and restored across them. Each colour scene has one alpha scene
"<root>cov/.../<k>" per paint and per layer landing, drawing its coverage alone
through the same clips, layers, saves and restores.
"lhgradient" scenes draw gradients in layers and have none.
"""
import random
import sys

import MakeBlendScenes as blends
from MakeBlendScenes import FONT, FORMATS, GLYPHS, Picker, background, emit, \
    emit_all, lines, outlines, scene

COPY = blends.COPY
MODES = range(28)
SIZE = 48
MAX_LAYERS = 3
SAVED_STATES = {"save": 1, "layer": 1, "layerrect": 1, "restore": -1,
                "endlayer": -1}
blends.num = lambda v: f"{v:.5g}" if isinstance(v, float) else str(v)


def coverage(name, size, steps):
    scene(name, size, size, "alpha")
    emit("fillcolor", 0, 0, 0, 1.0)
    emit_all(steps)


def clipped_everywhere(clips, size):
    return clips + [("fillrect", -1, -1, size + 2, size + 2)]


def probe(seed):
    pick = Picker(seed)
    rng = pick.rng
    size = 24

    def many_rects():
        return [("rect", x, y, 1, pick.height())
                for y in range(size) for x in range(size)] + [("clip",)]

    kinds = {
        "plain": (lambda: [], 1.0, ("layer",)),
        "alpha": (lambda: [], None, ("layer",)),
        "nearlyOpaque": (lambda: [], 0.999, ("layer",)),
        "coverage": (many_rects, 1.0, ("layer",)),
        "coverageAlpha": (many_rects, None, ("layer",)),
        "ellipse": (lambda: [("ellipse", 3.3, 2.4, 26, 27.5), ("clip",)],
                    1.0, ("layer",)),
        "box": (lambda: [("rect", 3.3, 2.4, 20.5, 21.5), ("clip",)],
                1.0, ("layer",)),
        "wholeBox": (lambda: [("rect", 3, 2, 20, 21), ("clip",)],
                     1.0, ("layer",)),
        "rect": (lambda: [], 1.0, ("layerrect", 3.3, 2.4, 20.5, 21.5)),
        "rectInBox": (lambda: [("rect", 3.3, 2.4, 20.5, 21.5), ("clip",)],
                      1.0, ("layerrect", 8.5, 9, 6, 7.5)),
        "rectInEllipse": (lambda: [("ellipse", 3.3, 2.4, 26, 27.5), ("clip",)],
                          1.0, ("layerrect", 11, 12, 7, 6)),
    }
    for mode in MODES:
        for fmt in FORMATS:
            for kind, (make_clips, alpha, layer) in kinds.items():
                name = f"{mode}/{kind}/{fmt}"
                clips = make_clips()
                scene(f"lp/{name}", size, size, fmt)
                background(pick, size, size, 1, 1)
                emit_all(clips)
                emit("blend", mode)
                emit("alpha", rng.random() if alpha is None else alpha)
                emit(*layer)
                background(pick, size, size, 1, 1)
                emit("endlayer")
                coverage(f"lpcov/{name}/0", size,
                         clipped_everywhere(clips, size))


class Drawing:
    """A random scene and the coverage of its clips and paints."""

    def __init__(self, pick):
        self.pick = pick
        self.rng = pick.rng
        self.coverages = []
        self.log = [("save",)] * MAX_LAYERS
        self.open_layers = 0

    def change(self, *steps):
        """Emits steps that only change the state or the open layers."""
        emit_all(steps)
        self.log += steps

    def rect(self):
        rng = self.rng
        x, y = rng.uniform(-4, SIZE - 14), rng.uniform(-4, SIZE - 14)
        w, h = rng.uniform(6, 40), rng.uniform(6, 40)
        if rng.random() < 0.4:
            return tuple(round(v) for v in (x, y, w, h))
        return x, y, w, h

    def point(self):
        return (self.rng.uniform(-2, SIZE + 2), self.rng.uniform(-2, SIZE + 2))

    def shape(self):
        rng = self.rng
        kind = rng.randrange(5)
        if kind == 0:
            return [("fillrect", *self.rect())]
        if kind == 1:
            return [("rect", *self.rect()), ("fill",)]
        if kind == 2:
            return [("ellipse", *self.rect()), ("fill",)]
        if kind == 3:
            return [("m", *self.point()), ("l", *self.point()),
                    ("c", *self.point(), *self.point(), *self.point()), ("z",),
                    (rng.choice(["fill", "eofill"]),)]
        pixels = rng.choice([13, 17, 26, 33])
        return [("font", FONT, pixels), ("smooth", rng.choice([0, 1])),
                ("subpixel", 1),
                ("glyph", rng.choice(GLYPHS), rng.uniform(0, SIZE - pixels),
                 rng.uniform(4, SIZE - pixels))]

    def paint(self):
        steps = self.shape()
        colour = self.pick.colour(0.35)
        emit("fillcolor", *colour)
        emit("alpha", self.rng.choice([1.0, 1.0, self.pick.part()]))
        emit_all(steps)
        self.cover(self.log + [("fillcolor", *colour[:3], 1.0)] + steps)

    def clips(self):
        for _ in range(self.rng.choice([0, 1, 1, 2])):
            shape = self.rng.choice(["rect", "rect", "ellipse"])
            self.change((shape, *self.rect()), ("clip",))

    def cover(self, steps):
        """Records steps, all the scene's clips and layers so far with one thing
        drawn. The layers still open land with the first saves' state, so
        without a clip."""
        saved = sum(SAVED_STATES.get(words[0], 0) for words in steps)
        closed = []
        for still_open in range(self.open_layers, 0, -1):
            closed += [("restore",)] * (saved - still_open) + [("endlayer",)]
            saved = still_open - 1
        self.coverages.append(steps + closed)

    def layer(self, mode, depth):
        rng = self.rng
        unbalanced = rng.random() < 0.15
        self.change(("save",))
        self.clips()
        emit("blend", mode)
        emit("alpha", rng.choice([1.0, 1.0, 0.999, rng.random()]))
        layer = ("layer",) if rng.random() < 0.6 \
            else ("layerrect", *self.rect())
        self.change(layer)
        self.open_layers += 1
        inside = len(self.log)
        for _ in range(rng.randint(0, 3)):
            if rng.random() < 0.3:
                emit("blend", rng.choice(MODES))
            self.paint()
        if depth < MAX_LAYERS and rng.random() < 0.5:
            self.layer(rng.choice(MODES), depth + 1)
            self.paint()
        if unbalanced:
            self.change((rng.choice(["save", "restore"]),))
            self.paint()
        self.change(("endlayer",))
        self.open_layers -= 1
        self.cover(self.log[:inside] + clipped_everywhere([], SIZE)
                   + self.log[inside:])
        if rng.random() < 0.3:
            self.paint()
        self.change(("restore",))


def heldout(seed):
    pick = Picker(seed)
    rng = pick.rng
    for mode in MODES:
        for i in range(40):
            name = f"{mode}/{i}"
            drawing = Drawing(pick)
            scene(f"lh/{name}", SIZE, SIZE, FORMATS[i % 2])
            background(pick, SIZE, SIZE, *rng.choice([(2, 2), (3, 2), (12, 8)]))
            drawing.layer(mode, 1)
            for k, steps in enumerate(drawing.coverages):
                coverage(f"lhcov/{name}/{k}", SIZE, steps)

    for i in range(200):
        scene(f"lhgradient/{i}", 64, 64, FORMATS[i % 2])
        background(pick, 64, 64, 4, 4)
        emit("blend", rng.choice(MODES))
        emit("alpha", rng.choice([1.0, rng.random()]))
        if rng.random() < 0.5:
            emit("rect", rng.uniform(0, 20), rng.uniform(0, 20),
                 rng.uniform(20, 44), rng.uniform(20, 44))
            emit("clip")
        if rng.random() < 0.5:
            emit("layer")
        else:
            emit("layerrect", rng.uniform(0, 20), rng.uniform(0, 20),
                 rng.uniform(20, 44), rng.uniform(20, 44))
        if rng.random() < 0.5:
            emit("rect", rng.uniform(0, 30), rng.uniform(0, 30),
                 rng.uniform(20, 34), rng.uniform(20, 34))
            emit("clip")
        stops = [2, 0, *pick.colour(0.5), 1, *pick.colour(0.5)]
        options = rng.randrange(4)
        if i % 4 < 2:
            emit("linear", rng.uniform(0, 20), rng.uniform(0, 20),
                 rng.uniform(40, 64), rng.uniform(40, 64), options, *stops)
        else:
            centre = (rng.uniform(20, 44), rng.uniform(20, 44))
            emit("radial", *centre, 0, *centre, rng.uniform(15, 50), options,
                 *stops)
        emit("endlayer")


if __name__ == "__main__":
    outlines()
    if sys.argv[1] == "probe":
        probe(int(sys.argv[3]))
    else:
        heldout(int(sys.argv[3]))
    with open(sys.argv[2], "w", encoding="utf-8") as out:
        out.write("\n".join(lines) + "\n")
