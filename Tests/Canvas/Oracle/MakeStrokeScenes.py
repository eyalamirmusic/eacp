"""Random stroke scenes for checking eacp-canvas's strokes against CoreGraphics.

usage: MakeStrokeScenes.py scenes.txt seed

s-heldout1.txt, which CanvasTests reads, is seed 90210. Each scene
"hs/<kind>/<i>" strokes one path; after it the same path is recorded as
CGPathCreateCopyByStrokingPath's outline, "hso/<kind>/<i>", in user space, and
dashed scenes also record CGPathCreateCopyByDashingPath's dashes,
"hsd/<kind>/<i>".
"""
import math
import random
import sys

seed = int(sys.argv[2])
rng = random.Random(seed)
lines = []
SIZE = 64


def num(v):
    return repr(round(v, 4))


def emit(*words):
    lines.append(" ".join(num(w) if isinstance(w, float) else str(w) for w in words))


def pt(lo=4.0, hi=SIZE - 4.0):
    return rng.uniform(lo, hi), rng.uniform(lo, hi)


def width(lo=0.1, hi=30.0):
    return math.exp(rng.uniform(math.log(lo), math.log(hi)))


def polyline(points, closed):
    path = [("m", *pt())] + [("l", *pt()) for _ in range(points - 1)]
    return path + [("z",)] if closed else path


def curves(segments, closed):
    path = [("m", *pt())]
    for _ in range(segments):
        kind = rng.choice("lqcc")
        if kind == "l":
            path.append(("l", *pt()))
        elif kind == "q":
            path.append(("q", *pt(), *pt()))
        else:
            path.append(("c", *pt(), *pt(), *pt()))
    return path + [("z",)] if closed else path


def shape():
    x, y = pt(4.0, 36.0)
    w, h = rng.uniform(4.0, SIZE - 4.0 - x), rng.uniform(4.0, SIZE - 4.0 - y)
    kind = rng.choice(("rect", "ellipse", "rrect"))
    if kind == "rrect":
        return [(kind, x, y, w, h, rng.uniform(0.5, w / 2), rng.uniform(0.5, h / 2))]
    return [(kind, x, y, w, h)]


def dashes():
    count = rng.choice((1, 2, 2, 3, 4))
    lengths = [rng.choice((0.0, rng.uniform(0.5, 12.0))) if rng.random() < 0.15
               else rng.uniform(0.5, 12.0) for _ in range(count)]
    if sum(lengths) == 0.0:
        lengths[0] = 3.0
    return rng.uniform(-10.0, 20.0), lengths


def style(lo=0.1, hi=30.0):
    words = [("width", width(lo, hi)), ("cap", rng.randrange(3)),
             ("join", rng.randrange(3))]
    if rng.random() < 0.5:
        words.append(("miter", rng.uniform(1.0, 12.0)))
    return words


def transform(kind):
    angle = rng.uniform(0.0, 2 * math.pi)
    c, s = math.cos(angle), math.sin(angle)
    k = rng.uniform(0.5, 2.0)
    if kind == "rotate":
        m = (c * k, s * k, -s * k, c * k)
    elif kind == "flip":
        m = (c * k, s * k, s * k, -c * k)
    elif kind == "scale":
        m = (k, 0.0, 0.0, k * rng.uniform(0.4, 2.5))
    else:
        m = (k, rng.uniform(-0.6, 0.6), rng.uniform(-0.6, 0.6), k)
    centre = SIZE / 2
    return m + (centre - (m[0] + m[2]) * centre, centre - (m[1] + m[3]) * centre)


def emit_path(path):
    for element in path:
        emit(*element)


def stroke_scene(kind, i, path, words, ctm=None, colour=False, clip=None):
    name = f"{kind}/{i}"
    emit("scene", f"hs/{name}", SIZE, SIZE, "rgba" if colour else "alpha")
    if clip:
        emit_path(clip)
        emit(rng.choice(("clip", "eoclip")))
    if colour:
        emit("strokecolor", *[rng.random() for _ in range(3)], rng.uniform(0.3, 1.0))
    if ctm:
        emit("ctm", *ctm)
    for word in words:
        emit(*word)
    emit_path(path)
    emit("stroke")
    emit_path(path)
    emit("strokedinfo", f"hso/{name}")
    dash = [w for w in words if w[0] == "dash"]
    if dash:
        emit_path(path)
        emit("dashinfo", f"hsd/{name}", *dash[0][1:])


def with_dash(words):
    phase, lengths = dashes()
    return words + [("dash", phase, len(lengths), *lengths)]


for i in range(40):
    stroke_scene("polyline", i, polyline(rng.randrange(2, 7), False), style())
for i in range(30):
    stroke_scene("closed", i, polyline(rng.randrange(3, 7), True), style())
for i in range(40):
    stroke_scene("curve", i, curves(rng.randrange(1, 4), rng.random() < 0.3), style())
for i in range(20):
    stroke_scene("shape", i, shape(), style())
for i in range(40):
    path = rng.choice((polyline(rng.randrange(2, 6), rng.random() < 0.3),
                       curves(rng.randrange(1, 3), False), shape()))
    stroke_scene("dash", i, path, with_dash(style(0.5, 8.0)))
for i in range(40):
    path = polyline(rng.randrange(2, 6), rng.random() < 0.3)
    stroke_scene("thin", i, path, style(0.1, 1.0))
for i in range(40):
    kind = ("rotate", "flip", "scale", "skew")[i % 4]
    path = rng.choice((polyline(rng.randrange(2, 6), False), curves(2, False), shape()))
    words = style(0.1, 12.0)
    if rng.random() < 0.3:
        words = with_dash(words)
    stroke_scene(f"ctm/{kind}", i, path, words, ctm=transform(kind))
for i in range(30):
    path = rng.choice((polyline(rng.randrange(2, 6), rng.random() < 0.3),
                       curves(2, False), shape()))
    clip = shape() if rng.random() < 0.7 else polyline(5, True)
    stroke_scene("colour", i, path, style(0.3, 16.0), colour=True, clip=clip)

open(sys.argv[1], "w").write("\n".join(lines) + "\n")
