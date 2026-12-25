"""Image scenes for checking eacp-canvas's ColorCanvas against CoreGraphics.

usage: MakeImageScenes.py scenes.txt seed
           [ratios|reductions|transforms|shadows [transforms]]

Upright images with interpolation default, none and low:
  "iw/<mode>/<i>"  destinations of whole pixels, 1:1, enlarged and reduced
  "if/<mode>/<i>"  destinations with sides between pixels, 2 pixels or more
  "ig/<i>"         sides at multiples of 1/256, normal and copy
  "it/<i>"         a side of 0.05 to 2 pixels, normal and copy
  "ib/<i>"         larger images at whole pixels
  "ir/<i>"         exact ratios on an axis or both, half above all, at whole pixels
  "ih/<i>"         larger images halved on an axis or both
With "ratios" after the seed, only the last two. With "reductions", only these, "im"
in medium and "iq" in high, an axis or both reduced in most:
  "im/whole/<i>"    destinations of whole pixels: exact ratios, odd sizes, sizes
                    around the least reduction, an axis enlarged; every mode
  "im/between/<i>"  the same with sides between pixels, 2 pixels or more
  "im/large/<i>"    larger images at whole pixels
With "transforms", only "ia/<kind>/<none|low|medium|high>/<i>", under a "ctm":
  rotate, shear     any angle, enlarged and reduced, 2 pixels or more; every mode
  mirror, quarter   axes mirrored, or turned by quarters, most at whole pixels, half
                    of those at exact ratios; every mode
  thin              rotated, a side of 0.05 to 2 pixels, normal and copy
Each draws one or two images over a random background through up to two clips,
some in a layer. "<group>cov/.../<k>" draws the k-th one's clip coverage alone.
With "shadows", only "is/<kind>/...", one upright image a scene with a shadow, through
up to two clips, some in a layer, some scaled by a "ctm":
  whole/<mode>/<i>    destinations of whole pixels, default, none and low
  between/<mode>/<i>  sides between pixels, 2 pixels or more, default, none and low
  reduced/<mode>/<i>  medium and high by turns, whole pixels and between them
  thin/<i>            a side of 0.05 to 2 pixels, any quality, normal and copy
  covering/<i>        unscaled between pixels, larger than all that casts, any quality
With "shadows transforms", the same scenes with the images of "transforms", any quality:
  <rotate|shear|mirror|quarter>/<unit|rect>/<mode>/<i>  over the unit square, all of
                      the placement in the "ctm", or over another rect
  thinrotate/<i>      rotated, a side of 0.05 to 2 pixels, normal and copy
  coverturned/<i>     as "covering", mirrored or turned by quarters
"""
import math
import sys

import MakeBlendScenes as blends
from MakeBlendScenes import FORMATS, Picker, background, emit, emit_all, lines, \
    scene

COPY = blends.COPY
MODES = range(28)
WIDTH, HEIGHT = 64, 48
QUALITIES = (0, 1, 2)
HIGH, MEDIUM = 3, 4
RATIOS = [(1, 2), (1, 4), (1, 8), (3, 1), (4, 1), (8, 1), (4, 3), (3, 2), (8, 3)]
REDUCTIONS = [(2, 1), (3, 1), (4, 1), (4, 3), (8, 1), (9, 2), (8, 5), (8, 7)]


def picture(rng, largest):
    """The command naming a source image, and its size."""
    if rng.random() < 0.2:
        w, h = rng.randint(1, 3), rng.randint(1, 3)
        colours = [f"{rng.getrandbits(24):06x}" + rng.choice(["ff", "00", "80", "c3"])
                   for _ in range(w * h)]
        return ("pixels", w, h, *colours), w, h
    w, h = rng.randint(1, largest), rng.randint(1, largest)
    if rng.random() < 0.2:
        return ("ramp", w, h), w, h
    return ("noise", w, h, rng.getrandbits(32), rng.choice([0, 0, 1])), w, h


def scaled(rng, size):
    return size * math.exp(rng.uniform(-2, 1.1))


def whole(rng):
    command, w, h = picture(rng, 60)
    kind = rng.randrange(8)
    if kind < 3:
        size = w, h
    elif kind == 3:
        size = w, max(1, round(scaled(rng, h)))
    elif kind == 4:
        command = ("noise", 4 * (w // 4 + 1), h, rng.getrandbits(32), 0)
        size = w // 4 + 1, max(1, round(h * rng.uniform(0.2, 1.2)))
    else:
        size = [max(1, round(scaled(rng, v))) for v in (w, h)]
    return command, (rng.randint(-8, 24), rng.randint(-8, 20), *size)


def fraction(rng):
    command, w, h = picture(rng, 60)
    size = [max(2.0, scaled(rng, v)) for v in (w, h)]
    kind = rng.randrange(6)
    if kind == 0:
        size = float(w), float(h)
    x, y = rng.uniform(-8, 24), rng.uniform(-8, 20)
    if kind == 1:
        x, size[0] = round(x), max(2, round(size[0]))
    return command, (x, y, *size)


def grid(rng):
    command, rect = fraction(rng)
    steps = rng.choice([2, 4, 256])
    return command, [round(v * steps) / steps for v in rect]


def thin(rng):
    command, rect = fraction(rng)
    rect = list(rect)
    sides = rng.choice([(2,), (3,), (2, 3)])
    for side in sides:
        rect[side] = rng.uniform(0.05, 2)
    return command, rect


def large(rng):
    w, h = rng.randint(300, 900), rng.randint(300, 700)
    size = [(w, h), (2 * w, h), (w // 2, h // 2),
            (rng.randint(80, 900), rng.randint(80, 700))][rng.randrange(4)]
    command = ("noise", w, h, rng.getrandbits(32), rng.choice([0, 1]))
    return command, (rng.randint(-50, 20), rng.randint(-50, 20), *size)


def clips(rng, width, height):
    steps = []
    for _ in range(rng.choice([0, 0, 1, 1, 2])):
        kind = rng.choice(["whole", "rect", "ellipse"])
        box = (rng.uniform(-4, width / 3), rng.uniform(-4, height / 3),
               rng.uniform(width / 4, width), rng.uniform(height / 4, height))
        if kind == "whole":
            box = [round(v) for v in box]
        steps += [("ellipse" if kind == "ellipse" else "rect", *box), ("clip",)]
    return steps


def draw(pick, root, name, index, mode, make, width=WIDTH, height=HEIGHT,
         qualities=QUALITIES):
    rng = pick.rng
    scene(f"{root}/{name}", width, height, FORMATS[index % 2])
    background(pick, width, height, *rng.choice([(4, 4), (8, 3), (width, 6)]))
    coverages = []
    for _ in range(rng.choice([1, 1, 2])):
        clipping = clips(rng, width, height)
        command, rect, *transform = make(rng)
        in_layer = rng.random() < 0.25
        emit("save")
        emit_all(clipping)
        emit("interpolation", rng.choice(qualities))
        if in_layer:
            emit("blend", rng.choice([0, mode]))
            emit("alpha", rng.choice([1.0, rng.random()]))
            emit("layer")
        emit("blend", mode)
        emit("alpha", rng.choice([1.0, 1.0, 0.999, rng.random()]))
        emit(*command)
        for matrix in transform:
            emit("ctm", *matrix)
        emit("image", *rect)
        if in_layer:
            emit("endlayer")
        emit("restore")
        coverages.append(clipping)
    for k, clipping in enumerate(coverages):
        scene(f"{root}cov/{name}/{k}", width, height, "alpha")
        emit("fillcolor", 0, 0, 0, 1.0)
        emit_all(clipping)
        emit("fillrect", -1, -1, width + 2, height + 2)


def ratio(rng):
    size, pixels = [], []
    for largest in (100, 75):
        samples, onto = rng.choice(RATIOS + [(2, 1)] * 6)
        steps = rng.randint(1, largest // max(samples, onto))
        size.append(samples * steps)
        pixels.append(onto * steps)
        if rng.random() < 0.3:
            pixels[-1] = rng.randint(2, largest)
    command = ("noise", *size, rng.getrandbits(32), rng.choice([0, 1]))
    place = (0, 0) if rng.random() < 0.2 \
        else (rng.randint(-40, 40), rng.randint(-40, 40))
    return command, (*place, *pixels)


def large_half(rng):
    pixels = rng.randint(100, 600), rng.randint(100, 500)
    size = [2 * v for v in pixels]
    size[rng.randrange(2)] += rng.choice([0, 0, 1])
    command = ("noise", *size, rng.getrandbits(32), 1)
    return command, (rng.randint(-50, 100), rng.randint(-50, 100), *pixels)


def ratios(pick):
    for i in range(600):
        draw(pick, "ir", i, i, (0, COPY)[i // 2 % 2], ratio, 120, 90)
    for i in range(16):
        draw(pick, "ih", i, i, 0, large_half, 700, 600)


def reduced_side(rng, largest):
    """Samples and pixels of one axis: mostly an exact ratio, with or without the ends
    aligned (4k + 1 onto k + 1), or near the least reduction, or enlarged."""
    kind = rng.randrange(10)
    if kind < 5:
        samples, onto = rng.choice(REDUCTIONS)
        steps = rng.randint(1, largest // samples)
        extra = rng.choice([0, 0, 1])
        return samples * steps + extra, onto * steps + extra
    samples = rng.randint(2, largest)
    if kind == 5:
        samples = rng.randint(180, 420)
        return samples, samples - rng.randint(0, 3)
    if kind == 6:
        return samples, round(samples * rng.uniform(1, 2))
    if kind == 7:
        return 2 * samples + 1, rng.randint(1, 2 * samples)
    return samples, max(1, round(samples * rng.uniform(0.05, 1)))


def reduction(rng):
    sides = [reduced_side(rng, largest) for largest in (180, 140)]
    size = [side[0] for side in sides]
    if rng.random() < 0.2:
        command = ("ramp", *size)
    else:
        command = ("noise", *size, rng.getrandbits(32), rng.choice([0, 0, 1]))
    place = rng.randint(-30, 40), rng.randint(-30, 30)
    return command, (*place, *(side[1] for side in sides))


def reduction_between(rng):
    command, rect = reduction(rng)
    if rng.random() < 0.2:
        return command, [v + rng.randrange(4) / 4 for v in rect]
    return command, [max(2.0, v + rng.uniform(-1, 1)) if i > 1
                     else v + rng.random() for i, v in enumerate(rect)]


def large_reduction(rng):
    pixels = rng.randint(100, 500), rng.randint(100, 400)
    size = [round(v * rng.choice([1.004, 1.5, 2, 2.5, 3, 4])) for v in pixels]
    command = ("noise", *size, rng.getrandbits(32), rng.choice([0, 1]))
    return command, (rng.randint(-50, 100), rng.randint(-50, 100), *pixels)


def reductions(pick):
    for root, quality in (("im", MEDIUM), ("iq", HIGH)):
        for i in range(840):
            draw(pick, root, f"whole/{i}", i, i // 2 % 28, reduction, 120, 90,
                 (quality,))
        for i in range(300):
            draw(pick, root, f"between/{i}", i, (0, COPY)[i // 2 % 2],
                 reduction_between, 120, 90, (quality,))
        for i in range(10):
            draw(pick, root, f"large/{i}", i, 0, large_reduction, 600, 500,
                 (quality,))


def placed(rng, linear, rect, whole=False):
    """The matrix of `linear` that puts the rect's centre in the bitmap."""
    a, b, c, d = linear
    x, y = rect[0] + rect[2] / 2, rect[1] + rect[3] / 2
    tx = rng.uniform(20, 100) - a * x - c * y
    ty = rng.uniform(15, 75) - b * x - d * y
    if whole:
        tx, ty = round(tx), round(ty)
    return a, b, c, d, tx, ty


def turned_size(rng, w, h):
    size = [min(140.0, max(2.0, v * math.exp(rng.uniform(-2.3, 0.9))))
            for v in (w, h)]
    kind = rng.randrange(6)
    if kind == 0:
        size = [float(w), float(h)]
    elif kind == 1:
        scale = rng.uniform(0.3, 1.5)
        size = [max(2.0, w * scale), max(2.0, h * scale)]
    return size


def rotation(rng):
    command, w, h = picture(rng, 120)
    rect = rng.uniform(-30, 30), rng.uniform(-30, 30), *turned_size(rng, w, h)
    angle = math.radians(rng.choice([rng.uniform(0, 360), rng.uniform(-3, 3),
                                     30, 45, 135, 10]))
    cos, sin = math.cos(angle), math.sin(angle)
    return command, rect, placed(rng, (cos, sin, -sin, cos), rect)


def sheared(rng):
    command, w, h = picture(rng, 120)
    rect = rng.uniform(-30, 30), rng.uniform(-30, 30), *turned_size(rng, w, h)
    angle = rng.choice([0, rng.uniform(0, 2 * math.pi)])
    lean = rng.uniform(-1.2, 1.2)
    flip = rng.choice([-1, 1])
    cos, sin = math.cos(angle), math.sin(angle)
    linear = cos, sin, lean * cos - flip * sin, lean * sin + flip * cos
    return command, rect, placed(rng, linear, rect)


def in_quarters(rng, turns, flip):
    command, w, h = picture(rng, 110)
    whole = rng.random() < 0.7
    if rng.random() < 0.5:
        sides = [reduced_side(rng, largest) for largest in (110, 80)]
        w, h = (side[0] for side in sides)
        command = ("noise", w, h, rng.getrandbits(32), rng.choice([0, 0, 1]))
        size = [side[1] for side in sides]
    else:
        size = turned_size(rng, w, h)
    if whole:
        size = [max(1, round(v)) for v in size]
        rect = rng.randint(-30, 30), rng.randint(-30, 30), *size
    else:
        rect = rng.uniform(-30, 30), rng.uniform(-30, 30), *size
    if rng.random() < 0.3:
        cos, sin = math.cos(turns * math.pi / 2), math.sin(turns * math.pi / 2)
    else:
        cos, sin = ((1, 0), (0, 1), (-1, 0), (0, -1))[turns]
    linear = flip * cos, flip * sin, -sin, cos
    return command, rect, placed(rng, linear, rect, whole)


def mirrored(rng):
    return in_quarters(rng, *rng.choice([(0, -1), (2, -1), (2, 1)]))


def quarter_turned(rng):
    return in_quarters(rng, rng.choice([1, 3]), rng.choice([-1, 1]))


def thin_rotation(rng):
    command, rect, _ = rotation(rng)
    rect = list(rect)
    for side in rng.choice([(2,), (3,), (2, 3)]):
        rect[side] = rng.uniform(0.05, 2)
    angle = rng.uniform(0, 2 * math.pi)
    cos, sin = math.cos(angle), math.sin(angle)
    return command, rect, placed(rng, (cos, sin, -sin, cos), rect)


def transforms(pick):
    kinds = {"rotate": rotation, "shear": sheared, "mirror": mirrored,
             "quarter": quarter_turned}
    for level, quality in (("none", 1), ("low", 2), ("medium", MEDIUM),
                           ("high", HIGH)):
        for kind, make in kinds.items():
            for i in range(168):
                draw(pick, "ia", f"{kind}/{level}/{i}", i, i // 2 % 28, make,
                     120, 90, (quality,))
        for i in range(84):
            draw(pick, "ia", f"thin/{level}/{i}", i, (0, COPY)[i // 2 % 2],
                 thin_rotation, 120, 90, (quality,))


def shadow(rng):
    dx, dy = rng.uniform(-25, 25), rng.uniform(-25, 25)
    if rng.random() < 0.3:
        dx, dy = round(dx), round(dy)
    blur = rng.choice([0, 0, rng.uniform(0, 2), rng.uniform(0, 12),
                       rng.randint(1, 8)])
    return dx, dy, blur


def covering(rng):
    w, h = rng.randint(180, 260), rng.randint(170, 240)
    command = ("noise", w, h, rng.getrandbits(32), rng.choice([0, 0, 1]))
    return command, (-rng.uniform(55, 60), -rng.uniform(55, 60), float(w), float(h))


def under_ctm(rng, rect):
    """A scaling matrix and the rect it maps back onto `rect`."""
    sx, sy = rng.choice([0.5, 1, 2]), rng.choice([0.5, 1, 2])
    tx, ty = rng.randint(-9, 9), rng.randint(-9, 9)
    x, y, w, h = rect
    return (sx, 0, 0, sy, tx, ty), ((x - tx) / sx, (y - ty) / sy, w / sx, h / sy)


def shadowed(pick, name, index, mode, make, width, height, qualities):
    rng = pick.rng
    scene(f"is/{name}", width, height, FORMATS[index % 2])
    background(pick, width, height, *rng.choice([(4, 4), (8, 3), (width, 6)]))
    clipping = clips(rng, width, height)
    command, rect, *transform = make(rng)
    in_layer = rng.random() < 0.2
    emit_all(clipping)
    emit("interpolation", rng.choice(qualities))
    if in_layer:
        emit("alpha", rng.choice([1.0, rng.random()]))
        emit("layer")
    emit("shadow", *shadow(rng), *pick.colour())
    emit("blend", mode)
    emit("alpha", rng.choice([1.0, 1.0, rng.random()]))
    emit(*command)
    if not transform and rng.random() < 0.2:
        matrix, rect = under_ctm(rng, rect)
        transform = [matrix]
    for matrix in transform:
        emit("ctm", *matrix)
    emit("image", *rect)
    if in_layer:
        emit("endlayer")
    scene(f"iscov/{name}/0", width, height, "alpha")
    emit("fillcolor", 0, 0, 0, 1.0)
    emit_all(clipping)
    emit("fillrect", -1, -1, width + 2, height + 2)


def shadows(pick):
    every = (*QUALITIES, MEDIUM, HIGH)
    for mode in MODES:
        for i in range(40):
            shadowed(pick, f"whole/{mode}/{i}", i, mode, whole, WIDTH, HEIGHT,
                     QUALITIES)
            shadowed(pick, f"between/{mode}/{i}", i, mode, fraction, WIDTH, HEIGHT,
                     QUALITIES)
            shadowed(pick, f"reduced/{mode}/{i}", i, mode,
                     (reduction, reduction_between)[i // 4 % 2], 120, 90,
                     ((MEDIUM, HIGH)[i // 2 % 2],))
    for i in range(150):
        mode = (0, COPY)[i // 2 % 2]
        shadowed(pick, f"thin/{i}", i, mode, thin, WIDTH, HEIGHT, every)
        shadowed(pick, f"covering/{i}", i, mode, covering, WIDTH, HEIGHT, every)


def over_unit_square(make):
    """The same image, its rect moved into the transform."""
    def made(rng):
        command, (x, y, w, h), (a, b, c, d, tx, ty) = make(rng)
        matrix = (a * w, b * w, c * h, d * h,
                  a * x + c * y + tx, b * x + d * y + ty)
        return command, (0, 0, 1, 1), matrix
    return made


def covering_turned(rng):
    command, (_, _, w, h) = covering(rng)
    flip, linear = rng.choice([(-1, (1, 0)), (1, (-1, 0)), (1, (0, 1)),
                               (-1, (0, -1))])
    cos, sin = linear
    matrix = flip * cos, flip * sin, -sin, cos
    x, y = rng.uniform(28, 36), rng.uniform(20, 28)
    a, b, c, d = matrix
    return command, (-w / 2, -h / 2, w, h), (a, b, c, d, x, y)


def transformed_shadows(pick):
    every = (*QUALITIES, MEDIUM, HIGH)
    kinds = {"rotate": rotation, "shear": sheared, "mirror": mirrored,
             "quarter": quarter_turned}
    for mode in MODES:
        for kind, make in kinds.items():
            for i in range(12):
                shadowed(pick, f"{kind}/unit/{mode}/{i}", i, mode,
                         over_unit_square(make), 120, 90, every)
                shadowed(pick, f"{kind}/rect/{mode}/{i}", i, mode, make, 120, 90,
                         every)
    for i in range(150):
        mode = (0, COPY)[i // 2 % 2]
        shadowed(pick, f"thinrotate/{i}", i, mode, thin_rotation, 120, 90, every)
        shadowed(pick, f"coverturned/{i}", i, mode, covering_turned, WIDTH, HEIGHT,
                 every)


def main(path, seed, *only):
    pick = Picker(seed)
    if only == ("shadows",):
        shadows(pick)
    elif only == ("shadows", "transforms"):
        transformed_shadows(pick)
    elif only == ("reductions",):
        reductions(pick)
    elif only == ("transforms",):
        transforms(pick)
    else:
        if only != ("ratios",):
            everything(pick)
        ratios(pick)
    with open(path, "w", encoding="utf-8") as out:
        out.write("\n".join(lines) + "\n")


def everything(pick):
    for mode in MODES:
        for i in range(60):
            draw(pick, "iw", f"{mode}/{i}", i, mode, whole)
        for i in range(30):
            draw(pick, "if", f"{mode}/{i}", i, mode, fraction)
    for i in range(300):
        draw(pick, "ig", i, i, (0, COPY)[i // 2 % 2], grid)
        draw(pick, "it", i, i, (0, COPY)[i // 2 % 2], thin)
    for i in range(12):
        draw(pick, "ib", i, i, pick.rng.choice(MODES), large, 900, 700)


if __name__ == "__main__":
    main(sys.argv[1], int(sys.argv[2]), *sys.argv[3:])
