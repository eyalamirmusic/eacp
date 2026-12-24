"""Shadow scenes for checking eacp-canvas's ColorCanvas against CoreGraphics.

usage: MakeShadowScenes.py root scenes.txt seed [shapes | images]

"shapes", the default:

"<root>/<mode>/<i>" draws one fill, stroke or glyph with a shadow, partly outside
the bitmap or its clip, over a random background, per CGBlendMode. Its coverage
is recorded alone in "<root>cov/<mode>/<i>/shape/<left>/<bottom>", a bitmap of
the box CoreGraphics rasterizes the shape within, whose lower left pixel is at
(left, bottom), and that of its clip in "<root>cov/<mode>/<i>/clip".

"<root>state/<i>" draws whole-pixel rects while shadows, saves, restores, clips
and layers come and go, in every mode but clear, whose fills cast by what
CoreGraphics drew before them. No layer lands with a shadow set.

"images":

"<root>layer/<mode>/<i>" lands a layer of up to three shapes with a shadow, per
CGBlendMode, with coverage scenes as above in "<root>layercov", a shape's named
"shape/<left>/<bottom>/<k>" for the k-th in the layer.

"<root>gradient/<mode>/<i>" draws a linear or radial gradient with a shadow, the
coverage of its clip alone in "<root>gradientcov/<mode>/<i>/clip".

"<root>nested/<i>" draws whole-pixel rects in nested layers with shadows, clips
and unbalanced saves; "<root>nestedgradient/<i>" gradients among them.
"""
import math
import sys

import MakeBlendScenes as blends
from MakeBlendScenes import FONT, FORMATS, GLYPHS, Picker, background, emit, \
    emit_all, lines, outlines, scene

MODES = range(28)
CLEAR = 16
SCENES_PER_MODE = 60
IMAGE_SCENES_PER_MODE = 40
STATE_SCENES = 300
SIZE = 64
GRID = 64


def rounded(v):
    return int(math.copysign(math.floor(abs(v) + 0.5), v))


class Drawing:
    def __init__(self, pick):
        self.pick = pick
        self.rng = pick.rng

    def at(self, low, high):
        """On a grid that whole-pixel moves keep exact."""
        return round(self.rng.uniform(low, high) * GRID) / GRID

    def point(self):
        return self.at(-24, SIZE + 24), self.at(-24, SIZE + 24)

    def rect(self):
        x, y = self.at(-30, SIZE), self.at(-30, SIZE)
        w, h = self.at(1, 45), self.at(1, 45)
        if self.rng.random() < 0.4:
            return tuple(round(v) for v in (x, y, w, h))
        return x, y, w, h

    def clip(self):
        """The clip's steps and the box of its pixels: left, bottom, right, top."""
        kind = self.rng.choice(["none", "none", "whole", "part", "ellipse"])
        if kind == "none":
            return [], (0, 0, SIZE, SIZE)
        low = -10 if kind != "ellipse" else 0
        x, y = self.at(low, 46), self.at(low, 46)
        w, h = self.at(12, 30), self.at(12, 30)
        if kind == "whole":
            x, y, w, h = (round(v) for v in (x, y, w, h))
        box = (max(math.floor(x), 0), max(math.floor(y), 0),
               min(math.ceil(x + w), SIZE), min(math.ceil(y + h), SIZE))
        shape = "ellipse" if kind == "ellipse" else "rect"
        return [(shape, x, y, w, h), ("clip",)], box

    def shape(self, index):
        """Steps that draw at an offset, whose coordinates take it."""
        rng = self.rng
        kind = index % 10
        if kind < 2:
            x, y, w, h = self.rect()
            steps = [("fill",)] if kind else []
            verb = "rect" if kind else "fillrect"
            return lambda dx, dy: [(verb, x + dx, y + dy, w, h)] + steps
        if kind == 2:
            x, y, w, h = self.rect()
            return lambda dx, dy: [("ellipse", x + dx, y + dy, w, h), ("fill",)]
        if kind < 5:
            points = [self.point() for _ in range(rng.randint(3, 6))]
            paint = rng.choice(["fill", "eofill"])
            return lambda dx, dy: self.polyline(points, dx, dy) \
                + [("z",), (paint,)]
        if kind < 8:
            return self.stroke(kind)
        pixels = rng.choice([13, 17, 26, 33, 48, 120])
        glyph, smooth = rng.choice(GLYPHS), rng.choice([0, 1])
        x, y = self.at(-pixels / 2, SIZE), self.at(-pixels / 2, SIZE)
        return lambda dx, dy: [("font", FONT, pixels), ("smooth", smooth),
                               ("subpixel", 1), ("glyph", glyph, x + dx, y + dy)]

    @staticmethod
    def polyline(points, dx, dy):
        return [("m" if i == 0 else "l", x + dx, y + dy)
                for i, (x, y) in enumerate(points)]

    def stroke(self, kind):
        rng = self.rng
        points = [self.point() for _ in range(rng.randint(2, 4))]
        width = self.at(1.5, 12) if kind < 7 else rng.choice([0.5, 1.0])
        if kind == 6 and rng.random() < 0.5:
            points = [points[0], (points[1][0], points[0][1])]
        setup = [("width", width), ("cap", rng.randrange(3)),
                 ("join", rng.randrange(3))]
        if rng.random() < 0.3:
            setup.append(("dash", 0, 2, self.at(3, 9), self.at(2, 6)))
        return lambda dx, dy: setup + self.polyline(points, dx, dy) \
            + [("stroke",)]

    def alpha(self):
        return self.rng.choice([1.0, 1.0, 1.0, self.rng.random(),
                                self.rng.random(), self.rng.uniform(0, 0.02)])

    def shadow(self):
        rng = self.rng
        dx, dy = rng.uniform(-25, 25), rng.uniform(-25, 25)
        kind = rng.randrange(6)
        if kind == 0:
            dx, dy = round(dx), round(dy)
        elif kind == 1:
            dx, dy = round(dx) + 0.5, 0
        elif kind == 2:
            dx, dy = 0, round(dy) + 0.5
        blur = rng.choice([0, rng.uniform(0, 2), rng.uniform(0, 20),
                           rng.randint(1, 15)])
        return dx, dy, blur


def shadow_scene(drawing, root, mode, index):
    pick = drawing.pick
    name = f"{mode}/{index}"
    scene(f"{root}/{name}", SIZE, SIZE, FORMATS[index // 10 % 2])
    background(pick, SIZE, SIZE, *pick.rng.choice([(4, 4), (8, 5), (32, 32)]))
    clips, box = drawing.clip()
    dx, dy, blur = drawing.shadow()
    shape = drawing.shape(index)
    ink = [*pick.colour()[:3], drawing.alpha()]
    emit_all(clips)
    emit("shadow", dx, dy, blur, *pick.colour()[:3], drawing.alpha())
    emit("blend", mode)
    emit("alpha", drawing.alpha())
    emit("fillcolor", *ink)
    emit("strokecolor", *ink)
    emit_all(shape(0, 0))

    across = abs(rounded(dx)) + rounded(blur) + 1
    up = abs(rounded(dy)) + rounded(blur) + 1
    left, bottom = box[0] - across, box[1] - up
    scene(f"{root}cov/{name}/shape/{left}/{bottom}", box[2] + across - left,
          box[3] + up - bottom, "alpha")
    emit("fillcolor", *ink[:3], 1.0)
    emit("strokecolor", *ink[:3], 1.0)
    emit_all(shape(-left, -bottom))
    scene(f"{root}cov/{name}/clip", SIZE, SIZE, "alpha")
    emit("fillcolor", 0, 0, 0, 1.0)
    emit_all(clips)
    emit("fillrect", -1, -1, SIZE + 2, SIZE + 2)


def whole_rect(rng):
    return (rng.randint(-20, SIZE - 8), rng.randint(-20, SIZE - 8),
            rng.randint(4, 40), rng.randint(4, 40))


def state_steps(drawing, depth, has_shadow):
    pick, rng = drawing.pick, drawing.rng
    for _ in range(rng.randint(3, 7)):
        kind = rng.randrange(8)
        if kind < 2:
            emit("shadow", *drawing.shadow(), *pick.colour())
            has_shadow = True
        elif kind == 2:
            emit("rect", 0, 0, SIZE - rng.randrange(20), SIZE - rng.randrange(20))
            emit("clip")
        elif kind < 5 and depth < 3:
            emit("save")
            state_steps(drawing, depth + 1, has_shadow)
            emit("restore")
        elif not has_shadow and depth < 3:
            emit("alpha", rng.choice([1.0, rng.random()]))
            emit("blend", rng.choice(MODES))
            emit("layer")
            state_steps(drawing, depth + 1, False)
            emit("endlayer")
        emit("alpha", drawing.alpha())
        emit("blend", rng.choice([0, 0, *(m for m in MODES if m != CLEAR)]))
        emit("fillcolor", *pick.colour())
        emit("fillrect", *whole_rect(rng))


def state_scene(drawing, root, index):
    scene(f"{root}state/{index}", SIZE, SIZE, FORMATS[index % 2])
    background(drawing.pick, SIZE, SIZE, 8, 8)
    state_steps(drawing, 1, False)


def grown(box, shadow):
    dx, dy, blur = shadow
    across = abs(rounded(dx)) + rounded(blur) + 1
    up = abs(rounded(dy)) + rounded(blur) + 1
    return box[0] - across, box[1] - up, box[2] + across, box[3] + up


def shared(a, b):
    return max(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), min(a[3], b[3])


def layer_rect(drawing, box):
    """A rect that meets the box, and its whole pixels."""
    rng = drawing.rng
    x = drawing.at(box[0] - 15, box[2] - 2)
    y = drawing.at(box[1] - 15, box[3] - 2)
    w, h = max(box[0] - x, 0) + drawing.at(1, 25), \
        max(box[1] - y, 0) + drawing.at(1, 25)
    if rng.random() < 0.5:
        x, y, w, h = math.floor(x), math.floor(y), math.ceil(w), math.ceil(h) + 1
    return (x, y, w, h), (math.floor(x), math.floor(y), math.ceil(x + w),
                          math.ceil(y + h))


def clip_coverage(root, name, clips):
    scene(f"{root}cov/{name}/clip", SIZE, SIZE, "alpha")
    emit("fillcolor", 0, 0, 0, 1.0)
    emit_all(clips)
    emit("fillrect", -1, -1, SIZE + 2, SIZE + 2)


def layer_scene(drawing, root, mode, index):
    pick, rng = drawing.pick, drawing.rng
    root += "layer"
    name = f"{mode}/{index}"
    scene(f"{root}/{name}", SIZE, SIZE, FORMATS[index % 2])
    background(pick, SIZE, SIZE, *rng.choice([(4, 4), (8, 5), (32, 32)]))
    clips, box = drawing.clip()
    shadow = drawing.shadow()
    emit_all(clips)
    emit("shadow", *shadow, *pick.colour()[:3], drawing.alpha())
    emit("blend", mode)
    emit("alpha", drawing.alpha())
    area = grown(box, shadow)
    if rng.random() < 0.4:
        rect, whole = layer_rect(drawing, box)
        emit("layerrect", *rect)
        area = shared(area, grown(whole, shadow))
    else:
        emit("layer")
    shapes = []
    for _ in range(rng.choice([0, 1, 1, 2, 3])):
        ink = pick.colour()
        shape = drawing.shape(rng.randrange(10))
        emit("fillcolor", *ink)
        emit("strokecolor", *ink)
        emit_all(shape(0, 0))
        shapes.append((ink, shape))
    emit("endlayer")
    left, bottom, right, top = area
    for k, (ink, shape) in enumerate(shapes):
        scene(f"{root}cov/{name}/shape/{left}/{bottom}/{k}", right - left,
              top - bottom, "alpha")
        emit("fillcolor", *ink[:3], 1.0)
        emit("strokecolor", *ink[:3], 1.0)
        emit_all(shape(-left, -bottom))
    clip_coverage(root, name, clips)


def gradient(drawing):
    pick, rng = drawing.pick, drawing.rng
    stops = [2, 0, *pick.colour(0.3), 1, *pick.colour(0.3)]
    options = rng.randrange(4)
    if rng.random() < 0.5:
        emit("linear", *drawing.point(), *drawing.point(), options, *stops)
        return
    centre = drawing.point()
    if rng.random() < 0.5:
        emit("radial", *centre, 0, *centre, rng.uniform(5, 60), options, *stops)
    else:
        emit("radial", *centre, rng.uniform(0, 20), *drawing.point(),
             rng.uniform(5, 60), options, *stops)


def gradient_scene(drawing, root, mode, index):
    pick, rng = drawing.pick, drawing.rng
    root += "gradient"
    name = f"{mode}/{index}"
    scene(f"{root}/{name}", SIZE, SIZE, FORMATS[index % 2])
    background(pick, SIZE, SIZE, *rng.choice([(4, 4), (8, 5), (32, 32)]))
    clips, _ = drawing.clip()
    emit_all(clips)
    emit("shadow", *drawing.shadow(), *pick.colour()[:3], drawing.alpha())
    emit("blend", mode)
    emit("alpha", drawing.alpha())
    gradient(drawing)
    clip_coverage(root, name, clips)


def nested_steps(drawing, depth, draws_gradients):
    pick, rng = drawing.pick, drawing.rng
    for _ in range(rng.randint(2, 5)):
        kind = rng.randrange(8)
        if kind < 2:
            emit("shadow", *drawing.shadow(), *pick.colour())
        elif kind == 2:
            emit("rect", rng.randrange(-10, 20), rng.randrange(-10, 20),
                 SIZE - rng.randrange(20), SIZE - rng.randrange(20))
            emit("clip")
        elif kind == 3 and depth < 3:
            emit("save")
            nested_steps(drawing, depth + 1, draws_gradients)
            emit("restore")
        elif depth < 3:
            if rng.random() < 0.6:
                emit("shadow", *drawing.shadow(), *pick.colour())
            emit("alpha", rng.choice([1.0, rng.random()]))
            emit("blend", rng.choice([0, 0, *MODES]))
            if rng.random() < 0.5:
                emit("layer")
            else:
                emit("layerrect", *whole_rect(rng))
            if rng.random() < 0.9:
                nested_steps(drawing, depth + 1, draws_gradients)
            if rng.random() < 0.15:
                emit(rng.choice(["save", "restore"]))
            emit("endlayer")
        emit("alpha", drawing.alpha())
        emit("blend", rng.choice([0, 0, *(m for m in MODES if m != CLEAR)]))
        if draws_gradients and rng.random() < 0.5:
            gradient(drawing)
        else:
            emit("fillcolor", *pick.colour())
            emit("fillrect", *whole_rect(rng))


def nested_scene(drawing, root, group, index):
    scene(f"{root}{group}/{index}", SIZE, SIZE, FORMATS[index % 2])
    background(drawing.pick, SIZE, SIZE, 8, 8)
    for _ in range(3):
        emit("save")
    nested_steps(drawing, 1, group == "nestedgradient")


def shapes(drawing, root):
    for mode in MODES:
        for index in range(SCENES_PER_MODE):
            shadow_scene(drawing, root, mode, index)
    for index in range(STATE_SCENES):
        state_scene(drawing, root, index)


def images(drawing, root):
    for mode in MODES:
        for index in range(IMAGE_SCENES_PER_MODE):
            layer_scene(drawing, root, mode, index)
            gradient_scene(drawing, root, mode, index)
    for group in ("nested", "nestedgradient"):
        for index in range(STATE_SCENES):
            nested_scene(drawing, root, group, index)


def main():
    root, out, seed = sys.argv[1], sys.argv[2], int(sys.argv[3])
    kind = sys.argv[4] if len(sys.argv) > 4 else "shapes"
    drawing = Drawing(Picker(seed))
    outlines()
    {"shapes": shapes, "images": images}[kind](drawing, root)
    with open(out, "w", encoding="utf-8") as file:
        file.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
