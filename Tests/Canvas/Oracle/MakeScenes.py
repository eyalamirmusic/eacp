#!/usr/bin/env python3
"""Writes the scene file CanvasOracle draws. Usage: MakeScenes.py scenes.txt"""

import math
import random
import sys

FONT = "DejaVuSans.ttf"
BLEND_MODES = 28

lines = []


def emit(*words):
    lines.append(" ".join(
        repr(float(w)) if isinstance(w, float) else str(w) for w in words))


def scene(name, width, height, kind="alpha"):
    emit("scene", name, width, height, kind)


def edge_positions():
    """One vertical and one horizontal edge at every 1/256 of a pixel."""
    scene("edge/vertical", 8, 257)
    for step in range(257):
        emit("rect", 2.0 + step / 256, step, 3, 1)
        emit("fill")

    scene("edge/horizontal", 257, 8)
    for step in range(257):
        emit("rect", step, 2.0 + step / 256, 1, 3)
        emit("fill")

    scene("edge/verticalPath", 8, 257)
    for step in range(257):
        x = 2.0 + step / 256
        emit("m", x, step)
        emit("l", x + 3, step)
        emit("l", x + 3, step + 1)
        emit("l", x, step + 1)
        emit("l", x, step + 0.5)
        emit("z")
        emit("fill")


def corners():
    """A box's corner pixel at every pair of 1/16 offsets."""
    scene("edge/corner", 68, 68)
    for row in range(17):
        for column in range(17):
            x = column * 4 + 1 + column / 16
            y = row * 4 + 1 + row / 16
            emit("m", x, y)
            emit("l", column * 4 + 3, y)
            emit("l", column * 4 + 3, row * 4 + 3)
            emit("l", x, row * 4 + 3)
            emit("z")
            emit("fill")


def slopes(randomness):
    for index in range(48):
        angle = 2 * math.pi * index / 48 + 0.01
        scene(f"slope/{index}", 24, 24)
        dx, dy = 40 * math.cos(angle), 40 * math.sin(angle)
        emit("m", 12.3 - dx, 11.7 - dy)
        emit("l", 12.3 + dx, 11.7 + dy)
        emit("l", 12.3 + dx - dy, 11.7 + dy + dx)
        emit("l", 12.3 - dx - dy, 11.7 - dy + dx)
        emit("z")
        emit("fill")

    for index in range(64):
        scene(f"triangle/{index}", 24, 24)
        points = [(randomness.uniform(1, 23), randomness.uniform(1, 23))
                  for _ in range(3)]
        for command, point in zip("mll", points):
            emit(command, *point)
        emit("z")
        emit("fill")


def overlaps(randomness):
    for rule in ("fill", "eofill"):
        for index in range(24):
            scene(f"polygon/{rule}/{index}", 24, 24)
            for corner in range(9):
                emit("l" if corner else "m",
                     randomness.uniform(1, 23), randomness.uniform(1, 23))
            emit("z")
            emit(rule)

        for name, reverse in (("same", False), ("opposite", True)):
            scene(f"sharedPixel/{rule}/{name}", 8, 8)
            emit("rect", 1.0, 1.0, 3.5, 5)
            if reverse:
                emit("m", 4.5, 1), emit("l", 4.5, 6), emit("l", 7, 6), emit(
                    "l", 7, 1), emit("z")
            else:
                emit("rect", 4.5, 1.0, 2.5, 5)
            emit(rule)

            scene(f"coincident/{rule}/{name}", 8, 8)
            emit("rect", 1.25, 1.25, 4.5, 4.5)
            if reverse:
                emit("m", 1.25, 1.25), emit("l", 1.25, 5.75), emit(
                    "l", 5.75, 5.75), emit("l", 5.75, 1.25), emit("z")
            else:
                emit("rect", 1.25, 1.25, 4.5, 4.5)
            emit(rule)


def slivers():
    for index, width in enumerate((1 / 512, 1 / 256, 1 / 128, 1 / 64, 1 / 16)):
        scene(f"sliver/{index}", 16, 8)
        for copy in range(8):
            emit("rect", copy * 2 + 0.4, 1.0, width, 5)
        emit("fill")


def curves():
    for index, radius in enumerate((0.4, 1.0, 2.5, 5.0, 11.3, 29.0)):
        size = math.ceil(radius) * 2 + 4
        scene(f"circle/{index}", size, size)
        centre = size / 2 + 0.21
        emit("ellipse", centre - radius, centre - radius, 2 * radius, 2 * radius)
        emit("fill")

    scene("curve/cubic", 64, 64)
    emit("m", 3.3, 5.1)
    emit("c", 70, 10, -10, 50, 60.2, 60.7)
    emit("l", 3.3, 60)
    emit("z")
    emit("fill")

    scene("curve/quad", 64, 64)
    emit("m", 3.3, 5.1)
    emit("q", 62, 8, 60.2, 60.7)
    emit("z")
    emit("fill")

    scene("curve/roundedRect", 48, 32)
    emit("rrect", 2.5, 2.5, 43, 27, 9, 9)
    emit("fill")


def path_geometry():
    scene("geometry", 1, 1, "alpha")
    for name, words in {
        "ellipse": ("ellipse", 0, 0, 100, 60),
        "roundedRect": ("rrect", 0, 0, 100, 60, 12, 8),
        "arcQuarter": ("arc", 0, 0, 50, 0.0, math.pi / 2, 0),
        "arcSmall": ("arc", 0, 0, 50, 0.1, 0.4, 0),
        "arcLarge": ("arc", 0, 0, 50, 0.3, 5.9, 0),
        "arcClockwise": ("arc", 0, 0, 50, 0.3, 5.9, 1),
    }.items():
        emit(*words)
        emit("pathinfo", f"path/{name}")

    emit("m", 0, 0), emit("arcto", 50, 0, 50, 50, 20)
    emit("pathinfo", "path/arcTo")

    for cap in range(3):
        for join in range(3):
            emit("m", 0, 0), emit("l", 40, 0), emit("l", 20, 30)
            emit("strokeinfo", f"strokePath/line/{cap}/{join}", 8, cap, join, 10)

    emit("m", 0, 0), emit("c", 30, 60, 70, -60, 100, 0)
    emit("strokeinfo", "strokePath/curve", 8, 0, 0, 10)


def strokes():
    for index, width in enumerate((0.0, 0.25, 0.5, 1.0, 1.5, 3.0, 8.0)):
        scene(f"stroke/width/{index}", 40, 40)
        emit("width", width)
        emit("m", 6.2, 7.9), emit("l", 33.1, 12.4), emit("l", 14.7, 32.3)
        emit("stroke")

    for cap in range(3):
        for join in range(3):
            scene(f"stroke/style/{cap}/{join}", 40, 40)
            emit("width", 7), emit("cap", cap), emit("join", join)
            emit("m", 8, 9), emit("l", 31, 13), emit("l", 11, 30)
            emit("stroke")

    scene("stroke/curve", 64, 64)
    emit("width", 6.5)
    emit("m", 8, 8), emit("c", 70, 10, -10, 50, 56, 56), emit("stroke")

    for cap in range(3):
        scene(f"stroke/dash/{cap}", 64, 24)
        emit("width", 4), emit("cap", cap), emit("dash", 2.5, 3, 9, 5, 3)
        emit("m", 4, 12), emit("l", 60, 12.7), emit("stroke")

    scene("stroke/dashedRect", 48, 48)
    emit("width", 3), emit("dash", 0, 2, 7, 4)
    emit("rect", 6.5, 6.5, 35, 35), emit("stroke")

    scene("stroke/scaled", 48, 48)
    emit("ctm", 3, 0.4, -0.2, 0.8, 4, 4)
    emit("width", 4), emit("rect", 3, 6, 9, 38), emit("stroke")


def clips():
    scene("clip/half", 16, 16)
    emit("rect", 0, 0, 8.5, 16), emit("clip")
    emit("rect", 0, 0, 16, 16), emit("fill")

    scene("clip/twoShapes", 32, 32)
    emit("ellipse", 2.3, 2.3, 22, 22), emit("clip")
    emit("ellipse", 8.1, 8.1, 22, 22), emit("clip")
    emit("ellipse", 4.6, 4.6, 24, 24), emit("fill")


def blending(randomness):
    """Each pixel is one random straight-alpha source over one destination."""
    size = 16
    pairs = [[tuple(randomness.randrange(256) / 255 for _ in range(4))
              for _ in range(2)] for _ in range(size * size)]
    pairs[:4] = [[(1.0, 0.0, 0.0, 1.0), (0.0, 1.0, 0.0, 1.0)],
                 [(0.5, 0.5, 0.5, 0.5), (1.0, 1.0, 1.0, 1.0)],
                 [(0.0, 0.0, 0.0, 0.0), (0.2, 0.4, 0.6, 0.8)],
                 [(1.0, 1.0, 1.0, 1.0), (0.0, 0.0, 0.0, 0.0)]]

    for opaque in (True, False):
        for mode in range(BLEND_MODES):
            name = "opaque" if opaque else "translucent"
            scene(f"blend/{name}/{mode}", size, size, "rgba")
            for index, (source, destination) in enumerate(pairs):
                cell = (index % size, index // size, 1, 1)
                alphas = (1.0, 1.0) if opaque else (source[3], destination[3])
                emit("blend", 17)
                emit("fillcolor", *destination[:3], alphas[1])
                emit("fillrect", *cell)
                emit("blend", mode)
                emit("fillcolor", *source[:3], alphas[0])
                emit("fillrect", *cell)

    scene("blend/readback", size, size, "rgba")
    emit("blend", 17)
    for index, (source, _) in enumerate(pairs):
        emit("fillcolor", *source)
        emit("fillrect", index % size, index // size, 1, 1)

    scene("blend/coverage", 256, 8, "opaque")
    emit("fillcolor", 1, 1, 1, 1), emit("fillrect", 0, 0, 256, 8)
    for row, shade in enumerate((0.0, 0.2, 0.4, 0.6, 0.8, 1.0)):
        emit("fillcolor", shade, 0.5, 1 - shade, 1)
        for step in range(256):
            emit("rect", step, row, 1, step / 256), emit("fill")


def layers():
    scene("layer/group", 32, 32, "rgba")
    emit("fillcolor", 0.9, 0.9, 0.6, 1), emit("fillrect", 0, 0, 32, 16)
    emit("alpha", 0.5), emit("layer")
    emit("fillcolor", 1, 0, 0, 1), emit("fillrect", 4, 4, 16, 16)
    emit("fillcolor", 0, 0, 1, 1), emit("fillrect", 12, 12, 16, 16)
    emit("endlayer")

    for index, blur in enumerate((0.0, 1.0, 2.0, 5.0, 10.0, 20.0)):
        scene(f"shadow/{index}", 96, 96, "rgba")
        emit("shadow", 4, -6, blur, 0, 0, 0, 1)
        emit("fillcolor", 1, 0, 0, 1), emit("fillrect", 32, 32, 32, 32)


def gradients():
    stops = (3, 0, 1, 0, 0, 1, 0.3, 0, 1, 0, 0.5, 1, 0, 0, 1, 1)
    scene("gradient/linear", 256, 4, "rgba")
    emit("linear", 10, 0, 246, 0, 0, *stops)

    scene("gradient/linearExtended", 64, 64, "rgba")
    emit("linear", 12, 9, 47, 51, 3, *stops)

    scene("gradient/radial", 64, 64, "rgba")
    emit("radial", 32, 32, 4, 32, 32, 28, 0, *stops)

    scene("gradient/twoCircles", 64, 64, "rgba")
    emit("radial", 20, 24, 3, 38, 34, 22, 3, *stops)


def text():
    scene("text", 1, 1)
    emit("font", FONT, 2048)
    emit("fontinfo", "font/units")
    glyphs = (36, 37, 42, 50, 54, 68, 69, 72, 74, 82, 86, 92)
    for glyph in glyphs:
        emit("glyphinfo", f"outline/{glyph}", glyph)

    for size in (7, 10, 13, 17, 24, 32, 40, 64):
        cell = math.ceil(size * 1.8) + 4
        for smooth in (0, 1):
            for tone, ink in enumerate((0.0, 0.5, 1.0) if smooth else (0.0,)):
                for phase in range(5 if size < 32 else 1):
                    scene(f"glyphs/{size}/{'smooth' if smooth else 'plain'}"
                          f"/{tone}/{phase}", cell * len(glyphs), cell)
                    emit("font", FONT, size)
                    emit("smooth", smooth), emit("subpixel", 1)
                    emit("fillcolor", ink, ink, ink, 1)
                    for index, glyph in enumerate(glyphs):
                        emit("glyph", glyph, index * cell + 4 + phase / 5,
                             math.ceil(size * 0.5) + 2)

    samples = {
        "latin": "The quick brown fox jumps over 13 lazy dogs, Wikipedia",
        "kerning": "AVATAR To Wa Yo LT fi fl ffi",
        "mixed": "abc \u05e9\u05dc\u05d5\u05dd def 123",
        "arabic": "\u0633\u0644\u0627\u0645 \u0639\u0644\u064a\u0643\u0645",
        "marks": "e\u0301 a\u0308 n\u0303 o\u0302",
    }
    emit("font", FONT, 14)
    emit("fontinfo", "font/14")
    for name, sample in samples.items():
        emit("lineinfo", f"line/{name}", sample)

    paragraph = ("Lorem ipsum dolor sit amet, consectetur adipiscing elit; "
                 "well-known (parenthesised) words, https://example.com/a/b and "
                 "non\u00a0breaking \u4e2d\u6587\u5b57\u7b26 text\u2014ends.")
    for width in (60, 100, 150, 220):
        emit("breakinfo", f"break/{width}", width, paragraph)

    scene("text/line", 440, 32, "opaque")
    emit("fillcolor", 1, 1, 1, 1), emit("fillrect", 0, 0, 440, 32)
    emit("font", FONT, 14), emit("smooth", 1), emit("subpixel", 1)
    emit("fillcolor", 0, 0, 0, 1)
    emit("text", 8.3, 10, samples["latin"])


def main():
    randomness = random.Random(20261223)
    edge_positions()
    corners()
    slopes(randomness)
    overlaps(randomness)
    slivers()
    curves()
    path_geometry()
    strokes()
    clips()
    blending(randomness)
    layers()
    gradients()
    text()

    with open(sys.argv[1], "w", encoding="utf-8") as out:
        out.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
