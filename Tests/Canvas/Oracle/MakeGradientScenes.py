"""Random gradient scenes for checking eacp-canvas's gradients against CoreGraphics.

usage: MakeGradientScenes.py scenes.txt seed

Writes scenes "hg/<group>/<i>", each drawing linear or radial gradients
(g2-heldout1.txt is seed 90210). The groups:

  linear/axis      horizontal and vertical linear gradients
  linear/oblique   linear gradients at any angle
  stops            unsorted, coincident, inner and single stops, and stops
                   outside 0 to 1
  radial/centred   concentric circles
  radial/inside    one circle inside the other, off centre
  radial/apart     circles apart or overlapping, equal radii, zero radii
  clip             rect, ellipse and nested clips
  paint            global alpha, normal, copy and clear over a background
  transform        scale, rotation, shear and reflection
  opaque           the opaque format
"""
import math
import random
import sys

COPY = 17
CLEAR = 16
NORMAL = 0
lines = []


def num(v):
    return repr(v) if isinstance(v, float) else str(v)


def emit(*words):
    lines.append(" ".join(num(w) for w in words))


class Picker:
    def __init__(self, seed):
        self.rng = random.Random(seed)

    def part(self):
        k = self.rng.random()
        if k < 0.3:
            return self.rng.randrange(256) / 255
        if k < 0.4:
            return self.rng.choice([0.0, 1.0])
        return self.rng.random()

    def colour(self, opaque_share=0.5):
        c = [self.part() for _ in range(4)]
        if self.rng.random() < opaque_share:
            c[3] = 1.0
        return c

    def coordinate(self, limit):
        """Whole, half or any position, sometimes past the bitmap."""
        v = self.rng.uniform(-0.2 * limit, 1.2 * limit)
        k = self.rng.random()
        if k < 0.3:
            return float(round(v))
        if k < 0.45:
            return round(v * 2) / 2
        return v

    def options(self):
        return self.rng.randrange(4)

    def stops(self, kind="plain"):
        rng = self.rng
        count = rng.choice([2, 2, 2, 3, 4, 5])
        locations = sorted(rng.random() for _ in range(count))
        locations[0], locations[-1] = 0.0, 1.0
        if kind == "unsorted":
            rng.shuffle(locations)
        elif kind == "coincident":
            i = rng.randrange(count - 1)
            locations[i + 1] = locations[i]
        elif kind == "inner":
            locations = sorted(rng.uniform(0.05, 0.95) for _ in range(count))
        elif kind == "single":
            locations = [rng.random()]
        elif kind == "outside":
            locations[rng.randrange(count)] = rng.choice([-0.1, 1.1, 1.0001])
        words = [len(locations)]
        for location in locations:
            words += [location, *self.colour()]
        return words


def heldout(seed):
    pick = Picker(seed)
    rng = pick.rng

    def size():
        return rng.randrange(24, 161), rng.randrange(16, 121)

    def linear(w, h, direction=None, stops_kind="plain"):
        x0, y0 = pick.coordinate(w), pick.coordinate(h)
        if direction is None:
            x1, y1 = pick.coordinate(w), pick.coordinate(h)
        else:
            length = rng.uniform(2, 1.2 * max(w, h))
            if rng.random() < 0.4:
                length = float(round(length))
            x1 = x0 + length * direction[0]
            y1 = y0 + length * direction[1]
        emit("linear", x0, y0, x1, y1, pick.options(), *pick.stops(stops_kind))

    def radial(w, h, geometry, stops_kind="plain"):
        cx, cy = pick.coordinate(w), pick.coordinate(h)
        r_big = rng.uniform(2, 0.8 * max(w, h))
        if geometry == "centred":
            r0, r1 = r_big * rng.choice([0, 0, rng.random()]), r_big
            if rng.random() < 0.5:
                r0, r1 = r1, r0
            c1 = (cx, cy)
        elif geometry == "inside":
            r_small = r_big * rng.uniform(0, 0.8)
            room = r_big - r_small
            a = rng.uniform(0, 2 * math.pi)
            d = room * rng.uniform(0.05, 0.95)
            c1 = (cx + d * math.cos(a), cy + d * math.sin(a))
            r0, r1 = (r_small, r_big) if rng.random() < 0.7 else (r_big, r_small)
        else:
            kind = rng.choice(["apart", "apart", "equal", "zero", "overlap"])
            r0 = rng.uniform(0, 0.4 * r_big)
            r1 = rng.uniform(0, 0.4 * r_big)
            if kind == "equal":
                r1 = r0
            if kind == "zero":
                r0 = r1 = 0.0
            a = rng.uniform(0, 2 * math.pi)
            d = r0 + r1 + rng.uniform(0, r_big)
            if kind == "overlap":
                d = abs(r1 - r0) + rng.uniform(0.1, 0.5) * r_big
            c1 = (cx + d * math.cos(a), cy + d * math.sin(a))
        emit("radial", cx, cy, r0, c1[0], c1[1], r1, pick.options(),
             *pick.stops(stops_kind))

    def any_gradient(w, h):
        if rng.random() < 0.5:
            linear(w, h)
        else:
            radial(w, h, rng.choice(["centred", "inside", "apart"]))

    def scenes(group, count, body, kind="rgba"):
        for i in range(count):
            w, h = size()
            emit("scene", f"hg/{group}/{i}", w, h, kind)
            body(w, h)

    def oblique():
        a = rng.uniform(0, 2 * math.pi)
        return math.cos(a), math.sin(a)

    scenes("linear/axis", 30, lambda w, h: linear(
        w, h, rng.choice([(1, 0), (-1, 0), (0, 1), (0, -1)])))
    scenes("linear/oblique", 30, lambda w, h: linear(w, h, oblique()))
    def odd_stops(w, h):
        kind = rng.choice(["unsorted", "coincident", "inner", "single", "outside"])
        if rng.random() < 0.5:
            linear(w, h, stops_kind=kind)
        else:
            radial(w, h, "centred", stops_kind=kind)

    scenes("stops", 30, odd_stops)
    scenes("radial/centred", 30, lambda w, h: radial(w, h, "centred"))
    scenes("radial/inside", 30, lambda w, h: radial(w, h, "inside"))
    scenes("radial/apart", 30, lambda w, h: radial(w, h, "apart"))

    def clipped(w, h):
        for _ in range(rng.choice([1, 1, 2])):
            x0, y0 = pick.coordinate(w), pick.coordinate(h)
            x1, y1 = pick.coordinate(w), pick.coordinate(h)
            shape = "rect" if rng.random() < 0.6 else "ellipse"
            emit(shape, min(x0, x1), min(y0, y1), abs(x1 - x0) + 1,
                 abs(y1 - y0) + 1)
            emit("clip")
        any_gradient(w, h)

    scenes("clip", 30, clipped)

    def painted(w, h):
        emit("fillcolor", *pick.colour())
        emit("fillrect", 0, 0, w, h)
        if rng.random() < 0.6:
            emit("alpha", rng.choice([rng.random(), rng.randrange(256) / 255]))
        mode = rng.choice([NORMAL, NORMAL, COPY, CLEAR])
        emit("blend", mode)
        if rng.random() < 0.5:
            x0, y0 = pick.coordinate(w), pick.coordinate(h)
            emit("ellipse", x0, y0, rng.uniform(4, w), rng.uniform(4, h))
            emit("clip")
        any_gradient(w, h)

    scenes("paint", 30, painted)

    def transformed(w, h):
        kind = rng.choice(["scale", "rotate", "shear", "flip"])
        if kind == "scale":
            m = [rng.uniform(0.3, 3), 0, 0, rng.uniform(0.3, 3)]
        elif kind == "rotate":
            a = rng.uniform(0, 2 * math.pi)
            s = rng.uniform(0.5, 2)
            m = [s * math.cos(a), s * math.sin(a), -s * math.sin(a), s * math.cos(a)]
        elif kind == "shear":
            m = [1, rng.uniform(-1, 1), rng.uniform(-1, 1), 1]
        else:
            m = rng.choice([[-1, 0, 0, 1], [1, 0, 0, -1]])
        tx = rng.uniform(0, w) if m[0] < 0 else rng.uniform(-w / 4, w / 4)
        ty = rng.uniform(0, h) if m[3] < 0 else rng.uniform(-h / 4, h / 4)
        emit("ctm", *[float(v) for v in m], tx, ty)
        any_gradient(w, h)

    scenes("transform", 30, transformed)
    scenes("opaque", 20, any_gradient, kind="opaque")


if __name__ == "__main__":
    heldout(int(sys.argv[2]))
    emit("scene", "end", 1, 1, "alpha")
    open(sys.argv[1], "w").write("\n".join(lines) + "\n")
