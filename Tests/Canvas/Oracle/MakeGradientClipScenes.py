"""Gradients under random clips, for checking where eacp-canvas's ColorCanvas
starts the dither tile against CoreGraphics.

usage: MakeGradientClipScenes.py scenes.txt seed [count]

Scenes "gc/single/<i>" draw one gradient under one clip, "gc/nested/<i>" under
two or three; "gccov/.../0" draws the coverage of the same clips. Many clip
sides fall just short of or past a whole pixel, and many clips leave the bitmap.
"""
import random
import sys

SIZE = 64
SHAPES = ("ellipse", "rrect", "rect", "polygon", "polygon", "curve", "contours",
          "grid")


class Maker:
    def __init__(self, seed):
        self.rng = random.Random(seed)
        self.lines = []

    def emit(self, *words):
        self.lines.append(
            " ".join(repr(w) if isinstance(w, float) else str(w) for w in words))

    def sliver(self):
        return 10 ** self.rng.uniform(-5, -1.3)

    def coordinate(self, on_grid=False):
        value = self.rng.uniform(-14, SIZE + 14)
        kind = self.rng.random()
        if on_grid or kind < 0.15:
            return round(value * 2) / 2
        if kind < 0.5:
            return round(value) + self.rng.choice([-1, 1]) * self.sliver()
        return value

    def points(self, count, on_grid=False):
        return [self.coordinate(on_grid) for _ in range(2 * count)]

    def polygon(self, corners, on_grid=False):
        steps = [("m", *self.points(1, on_grid))]
        steps += [("l", *self.points(1, on_grid)) for _ in range(corners - 1)]
        return steps + [("z",)]

    def box(self):
        x, y = min(self.coordinate(), 40.0), min(self.coordinate(), 40.0)
        width, height = self.rng.uniform(12, 60), self.rng.uniform(12, 60)
        if self.rng.random() < 0.4:
            width = round(x + width) + self.sliver() - x
            height = round(y + height) + self.sliver() - y
        return x, y, width, height

    def shape(self):
        kind = self.rng.choice(SHAPES)
        if kind == "rrect":
            radius = self.rng.uniform(1, 5)
            return [(kind, *self.box(), radius, radius)]
        if kind in ("ellipse", "rect"):
            return [(kind, *self.box())]
        if kind == "polygon":
            return self.polygon(self.rng.randint(3, 6))
        if kind == "grid":
            return self.polygon(self.rng.randint(3, 7), True)
        if kind == "contours":
            return self.polygon(3) + self.polygon(self.rng.randint(3, 5))
        return [("m", *self.points(1)), ("c", *self.points(3)),
                ("q", *self.points(2)), ("z",)]

    def gradient(self):
        rng = self.rng
        colours = [rng.random() for _ in range(8)]
        stops = (2, 0, *colours[:4], 1, *colours[4:])
        options = rng.choice([0, 1, 2, 3, 3])
        if rng.random() < 0.6:
            ends = [rng.uniform(0, SIZE - 4) for _ in range(4)]
            return ("linear", *ends, options, *stops)
        centre = (rng.uniform(10, 54), rng.uniform(10, 54))
        return ("radial", *centre, 0, *centre, rng.uniform(15, 50), options, *stops)

    def scene(self, index):
        clips = []
        count = self.rng.choice([1, 1, 2, 3])
        for _ in range(count):
            clips += self.shape()
            clips.append((self.rng.choice(["clip", "clip", "eoclip"]),))
        name = f"{'single' if count == 1 else 'nested'}/{index}"
        self.emit("scene", f"gc/{name}", SIZE, SIZE, "rgba")
        self.emit("blend", self.rng.choice([0, 17]))
        for step in clips + [self.gradient()]:
            self.emit(*step)
        self.emit("scene", f"gccov/{name}/0", SIZE, SIZE, "alpha")
        for step in clips:
            self.emit(*step)
        self.emit("fillcolor", 0, 0, 0, 1)
        self.emit("fillrect", 0, 0, SIZE, SIZE)


if __name__ == "__main__":
    maker = Maker(int(sys.argv[2]))
    for i in range(int(sys.argv[3]) if len(sys.argv) > 3 else 800):
        maker.scene(i)
    with open(sys.argv[1], "w", encoding="utf-8") as out:
        out.write("\n".join(maker.lines) + "\n")
