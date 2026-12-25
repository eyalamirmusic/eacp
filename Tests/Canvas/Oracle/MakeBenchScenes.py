"""Scenes for CanvasComputeBench, drawn with the glyph outlines of gheldout2.

usage: MakeBenchScenes.py gheldout2.txt scenes.txt

bench/shapes1080 and bench/shapes4k are mixed shapes at 1080p and 4K;
bench/page/plain and bench/page/smooth are pages of 13 pt text at 2x (26 px
glyphs, 50 lines of up to 70) in black, unsmoothed and smoothed;
bench/colorpage/plain and bench/colorpage/smooth are the same text in five
colours on a background with translucent panels, in rgba; bench/clipcards is
720 cards, each drawn as save, clip to its rounded or plain rect, fills and
three glyphs, restore; bench/gradientcards is a page-high linear gradient
under 720 cards, each clipped to its rounded or plain rect and filled with a
linear or radial gradient; bench/thinlines is lines at most a pixel wide in
rgba: a grid of 1 and 0.5 px lines, 12 chart-like polylines of 600 points,
10 dashed lines, 80 thin curves and 20 thin ellipses; bench/shadow/<blur> is
one 400x300 rounded rect without a shadow and with one of blur 4, 20 and 60;
bench/layercards is 720 cards in a page-wide
transparency layer, each a layer of its own at an alpha below 1, every fourth in
multiply, with a rounded rect, a translucent ellipse and three glyphs;
bench/shadowcards is 96 rounded rects with shadows of blur 4, 12 and 24, every
fourth in a layer that casts it; bench/shadowgradients is 24 cards, each clipped
to a rounded rect and filled with a linear or radial gradient under those shadows.
Replay them with gheldout2.bin as the records.
"""
import math
import random
import sys

FONT = "DejaVuSans.ttf"
WIDTH, HEIGHT = 1224, 1584


def glyphsOf(path):
    ids = set()
    font = None
    for line in open(path):
        w = line.split()
        if not w:
            continue
        if w[0] == "font":
            font = w[1]
        elif w[0] == "scene":
            font = None
        elif w[0] == "glyph" and font == FONT:
            ids.add(w[1])
    return sorted(ids)


def text(lines, r, ids, inks=None):
    for row in range(50):
        if inks and row % 5 == 0:
            lines.append(f"fillcolor {inks[(row // 5) % len(inks)]}")
        y = HEIGHT - 80 - row * 29.5
        x = 72.0
        for col in range(70):
            if r.random() < 0.16:
                x += 8.3
                continue
            lines.append(f"glyph {r.choice(ids)} {x:.2f} {y:.2f}")
            x += r.uniform(9, 17)
            if x > WIDTH - 80:
                break


def page(lines, ids, name, smooth):
    lines.append(f"scene {name} {WIDTH} {HEIGHT} alpha")
    lines.append(f"font {FONT} 26")
    lines.append(f"smooth {smooth}")
    lines.append("subpixel 1")
    lines.append("fillcolor 0.0 0.0 0.0 1.0")
    text(lines, random.Random(7), ids)


def colorPage(lines, ids, name, smooth):
    r = random.Random(11)
    lines.append(f"scene {name} {WIDTH} {HEIGHT} rgba")
    lines.append("fillcolor 0.96 0.94 0.89 1.0")
    lines.append(f"fillrect 0 0 {WIDTH} {HEIGHT}")

    for k in range(14):
        red, green, blue = r.random(), r.random(), r.random()
        alpha = r.uniform(0.15, 0.55)
        lines.append(f"fillcolor {red:.3f} {green:.3f} {blue:.3f} {alpha:.3f}")
        x, y = r.uniform(-100, WIDTH - 200), r.uniform(-100, HEIGHT - 200)
        w, h = r.uniform(200, 700), r.uniform(120, 600)
        if k % 3 == 0:
            lines.append(f"fillrect {x:.2f} {y:.2f} {w:.2f} {h:.2f}")
        else:
            lines.append(f"rrect {x:.2f} {y:.2f} {w:.2f} {h:.2f} 18 18")
            lines.append("fill")

    lines.append(f"font {FONT} 26")
    lines.append(f"smooth {smooth}")
    lines.append("subpixel 1")
    inks = [
        "0.05 0.05 0.08 1.0",
        "0.70 0.10 0.12 1.0",
        "0.10 0.30 0.70 1.0",
        "0.05 0.45 0.20 0.85",
        "0.40 0.20 0.55 0.7",
    ]
    text(lines, r, ids, inks)


def clipCards(lines, ids, name):
    r = random.Random(13)
    lines.append(f"scene {name} {WIDTH} {HEIGHT} rgba")
    lines.append("fillcolor 0.93 0.94 0.96 1.0")
    lines.append(f"fillrect 0 0 {WIDTH} {HEIGHT}")
    lines.append(f"font {FONT} 26")
    lines.append("smooth 1")
    lines.append("subpixel 1")
    columns, rows = 24, 30
    cardWidth, cardHeight = WIDTH / columns, HEIGHT / rows

    for row in range(rows):
        for column in range(columns):
            x = column * cardWidth + 3
            y = row * cardHeight + 3
            w, h = cardWidth - 6, cardHeight - 6
            lines.append("save")
            if (row + column) % 4 == 0:
                lines.append(f"rect {x:.2f} {y:.2f} {w:.2f} {h:.2f}")
            else:
                lines.append(f"rrect {x:.2f} {y:.2f} {w:.2f} {h:.2f} 8 8")
            lines.append("clip")
            lines.append(f"fillcolor {r.random():.3f} {r.random():.3f} {r.random():.3f} 1.0")
            lines.append(f"fillrect {x - 2:.2f} {y - 2:.2f} {w + 4:.2f} {h + 4:.2f}")
            lines.append(f"fillcolor {r.random():.3f} {r.random():.3f} {r.random():.3f} 0.5")
            lines.append(
                f"ellipse {x + w * 0.4:.2f} {y - h * 0.3:.2f} {w:.2f} {h:.2f}"
            )
            lines.append("fill")
            lines.append("fillcolor 0.05 0.05 0.08 1.0")
            for k in range(3):
                lines.append(f"glyph {r.choice(ids)} {x + 4 + 12 * k:.2f} {y + 12:.2f}")
            lines.append("restore")


def gradientCards(lines, name):
    r = random.Random(17)
    lines.append(f"scene {name} {WIDTH} {HEIGHT} rgba")

    def stops(count):
        words = [str(count)]
        for k in range(count):
            location = k / (count - 1)
            words += [f"{location:.3f}"] + [f"{r.random():.3f}" for _ in range(3)]
            words.append(f"{0.6 + 0.4 * r.random():.3f}")
        return " ".join(words)

    lines.append(f"linear 0 0 0 {HEIGHT} 3 {stops(3)}")
    columns, rows = 24, 30
    cardWidth, cardHeight = WIDTH / columns, HEIGHT / rows

    for row in range(rows):
        for column in range(columns):
            x = column * cardWidth + 3
            y = row * cardHeight + 3
            w, h = cardWidth - 6, cardHeight - 6
            lines.append("save")
            if (row + column) % 3 == 0:
                lines.append(f"rect {x:.2f} {y:.2f} {w:.2f} {h:.2f}")
            else:
                lines.append(f"rrect {x:.2f} {y:.2f} {w:.2f} {h:.2f} 8 8")
            lines.append("clip")
            if (row + column) % 2 == 0:
                lines.append(
                    f"linear {x:.2f} {y:.2f} {x + w:.2f} {y + h:.2f} 3 {stops(2)}"
                )
            else:
                lines.append(
                    f"radial {x + w * 0.3:.2f} {y + h * 0.3:.2f} 0 "
                    f"{x + w / 2:.2f} {y + h / 2:.2f} {max(w, h) * 0.7:.2f} 3 {stops(3)}"
                )
            lines.append("restore")


def thinLines(lines, name):
    r = random.Random(17)
    lines.append(f"scene {name} {WIDTH} {HEIGHT} rgba")
    lines.append("fillcolor 1.0 1.0 1.0 1.0")
    lines.append(f"fillrect 0 0 {WIDTH} {HEIGHT}")

    for step, width, ink in [(8, 0.5, "0.85 0.87 0.9 1.0"), (40, 1, "0.6 0.62 0.68 1.0")]:
        lines.append(f"strokecolor {ink}")
        lines.append(f"width {width}")
        for x in range(0, WIDTH + 1, step):
            lines.append(f"m {x + 0.5} 0")
            lines.append(f"l {x + 0.5} {HEIGHT}")
            lines.append("stroke")
        for y in range(0, HEIGHT + 1, step):
            lines.append(f"m 0 {y + 0.5}")
            lines.append(f"l {WIDTH} {y + 0.5}")
            lines.append("stroke")

    for series in range(12):
        red, green, blue = r.random() * 0.8, r.random() * 0.8, r.random() * 0.8
        lines.append(f"strokecolor {red:.3f} {green:.3f} {blue:.3f} 0.9")
        lines.append(f"width {r.choice([1, 1, 0.75, 0.5])}")
        y = r.uniform(100, HEIGHT - 100)
        lines.append(f"m 0 {y:.3f}")
        for k in range(1, 601):
            y = min(HEIGHT - 10, max(10, y + r.gauss(0, 12)))
            lines.append(f"l {k * WIDTH / 600:.3f} {y:.3f}")
        lines.append("stroke")

    lines.append("dash 0 2 6 4")
    lines.append("strokecolor 0.2 0.2 0.25 1.0")
    lines.append("width 1")
    for k in range(10):
        y = r.uniform(0, HEIGHT)
        lines.append(f"m 0 {y:.3f}")
        lines.append(f"l {WIDTH} {y + r.uniform(-200, 200):.3f}")
        lines.append("stroke")
    lines.append("dash 0 0")

    for k in range(80):
        red, green, blue = r.random(), r.random(), r.random()
        lines.append(f"strokecolor {red:.3f} {green:.3f} {blue:.3f} 1.0")
        lines.append(f"width {r.uniform(0.3, 1.0):.3f}")
        points = [(r.uniform(0, WIDTH), r.uniform(0, HEIGHT)) for _ in range(4)]
        lines.append(f"m {points[0][0]:.2f} {points[0][1]:.2f}")
        lines.append(
            "c " + " ".join(f"{x:.2f} {y:.2f}" for x, y in points[1:])
        )
        lines.append("stroke")
        if k % 4 == 0:
            x, y = r.uniform(0, WIDTH - 300), r.uniform(0, HEIGHT - 300)
            lines.append(f"ellipse {x:.2f} {y:.2f} {r.uniform(40, 300):.2f} {r.uniform(40, 300):.2f}")
            lines.append("stroke")


def shape(lines, rng, w, h, size):
    kind = rng.randint(0, 5)
    cx, cy = rng.uniform(0, w), rng.uniform(0, h)
    s = size * rng.uniform(0.3, 1.0)
    if kind == 0:
        lines.append(f"rect {cx:.2f} {cy:.2f} {s:.2f} {s * 0.6:.2f}")
    elif kind == 1:
        lines.append(f"ellipse {cx:.2f} {cy:.2f} {s:.2f} {s * 0.7:.2f}")
    elif kind == 2:
        lines.append(
            f"rrect {cx:.2f} {cy:.2f} {s:.2f} {s * 0.8:.2f} {s * 0.1:.2f} {s * 0.1:.2f}"
        )
    elif kind == 3:
        n = rng.randint(3, 9)
        pts = [
            (
                cx + s * math.cos(2 * math.pi * k / n) * rng.uniform(0.5, 1),
                cy + s * math.sin(2 * math.pi * k / n) * rng.uniform(0.5, 1),
            )
            for k in range(n)
        ]
        lines.append(f"m {pts[0][0]:.2f} {pts[0][1]:.2f}")
        for x, y in pts[1:]:
            lines.append(f"l {x:.2f} {y:.2f}")
        lines.append("z")
    elif kind == 4:
        lines.append(f"m {cx:.2f} {cy:.2f}")
        lines.append(
            f"c {cx + s:.2f} {cy + s:.2f} {cx - s:.2f} {cy + s:.2f} {cx:.2f} {cy - s:.2f}"
        )
        lines.append(f"q {cx + s:.2f} {cy - s:.2f} {cx:.2f} {cy:.2f}")
        lines.append("z")
    else:
        lines.append(f"m {cx:.2f} {cy + s:.2f}")
        for k in range(1, 5):
            a = math.pi / 2 + k * 4 * math.pi / 5
            lines.append(f"l {cx + s * math.cos(a):.2f} {cy + s * math.sin(a):.2f}")
        lines.append("z")
    lines.append(rng.choice(["fill", "fill", "eofill"]))


def shadows(lines, name):
    for blur in (None, 4, 20, 60):
        lines.append(f"scene {name}/{'none' if blur is None else blur} 560 460 rgba")
        lines.append("fillcolor 0.96 0.94 0.89 1.0")
        lines.append("fillrect 0 0 560 460")
        if blur is not None:
            lines.append(f"shadow 0 -6 {blur} 0 0 0 0.4")
        lines.append("fillcolor 1.0 1.0 1.0 1.0")
        lines.append("rrect 80 80 400 300 16 16")
        lines.append("fill")


def shadowCards(lines, name):
    r = random.Random(23)
    lines.append(f"scene {name} {WIDTH} {HEIGHT} rgba")
    lines.append("fillcolor 0.93 0.94 0.96 1.0")
    lines.append(f"fillrect 0 0 {WIDTH} {HEIGHT}")
    columns, rows = 8, 12
    cardWidth, cardHeight = WIDTH / columns, HEIGHT / rows

    for row in range(rows):
        for column in range(columns):
            x = column * cardWidth + 16
            y = row * cardHeight + 16
            w, h = cardWidth - 32, cardHeight - 32
            lines.append("save")
            lines.append(f"shadow 0 -4 {(4, 12, 24)[column % 3]} 0 0 0 0.35")
            lines.append(f"fillcolor {r.random():.3f} {r.random():.3f} {r.random():.3f} 1.0")

            if (row + column) % 4 == 0:
                lines.append("layer")
                lines.append(f"rrect {x:.2f} {y:.2f} {w:.2f} {h:.2f} 8 8")
                lines.append("fill")
                lines.append("fillcolor 1.0 1.0 1.0 0.5")
                lines.append(f"ellipse {x + 8:.2f} {y + 8:.2f} {w - 16:.2f} {h / 2:.2f}")
                lines.append("fill")
                lines.append("endlayer")
            else:
                lines.append(f"rrect {x:.2f} {y:.2f} {w:.2f} {h:.2f} 8 8")
                lines.append("fill")

            lines.append("restore")


def shadowGradients(lines, name):
    r = random.Random(29)
    lines.append(f"scene {name} {WIDTH} {HEIGHT} rgba")
    lines.append("fillcolor 0.93 0.94 0.96 1.0")
    lines.append(f"fillrect 0 0 {WIDTH} {HEIGHT}")
    columns, rows = 4, 6
    cardWidth, cardHeight = WIDTH / columns, HEIGHT / rows

    def colour(alpha):
        return f"{r.random():.3f} {r.random():.3f} {r.random():.3f} {alpha}"

    for row in range(rows):
        for column in range(columns):
            x = column * cardWidth + 16
            y = row * cardHeight + 16
            w, h = cardWidth - 32, cardHeight - 32
            stops = f"2 0.0 {colour(1.0)} 1.0 {colour(0.3)}"
            lines.append("save")
            lines.append(f"rrect {x:.2f} {y:.2f} {w:.2f} {h:.2f} 12 12")
            lines.append("clip")
            lines.append(f"shadow 0 -4 {(4, 12, 24)[column % 3]} 0 0 0 0.35")

            if (row + column) % 2 == 0:
                lines.append(
                    f"linear {x:.2f} {y:.2f} {x + w:.2f} {y + h:.2f} 0 {stops}"
                )
            else:
                cx, cy = x + w / 2, y + h / 2
                lines.append(
                    f"radial {cx:.2f} {cy:.2f} 0 {cx:.2f} {cy:.2f} {h / 2:.2f} 0 {stops}"
                )

            lines.append("restore")


def layerCards(lines, ids, name):
    r = random.Random(19)
    lines.append(f"scene {name} {WIDTH} {HEIGHT} rgba")
    lines.append("fillcolor 0.93 0.94 0.96 1.0")
    lines.append(f"fillrect 0 0 {WIDTH} {HEIGHT}")
    lines.append(f"font {FONT} 26")
    lines.append("smooth 0")
    lines.append("subpixel 1")
    columns, rows = 24, 30
    cardWidth, cardHeight = WIDTH / columns, HEIGHT / rows

    lines.append("layer")
    for row in range(rows):
        for column in range(columns):
            x = column * cardWidth + 3
            y = row * cardHeight + 3
            w, h = cardWidth - 6, cardHeight - 6
            lines.append("save")
            lines.append(f"alpha {r.uniform(0.5, 0.95):.3f}")
            lines.append(f"blend {1 if (row + column) % 4 == 0 else 0}")
            lines.append(f"layerrect {x:.2f} {y:.2f} {w:.2f} {h:.2f}")
            lines.append(f"fillcolor {r.random():.3f} {r.random():.3f} {r.random():.3f} 1.0")
            lines.append(f"rrect {x:.2f} {y:.2f} {w:.2f} {h:.2f} 8 8")
            lines.append("fill")
            lines.append(f"fillcolor {r.random():.3f} {r.random():.3f} {r.random():.3f} 0.5")
            lines.append(
                f"ellipse {x + w * 0.4:.2f} {y - h * 0.3:.2f} {w:.2f} {h:.2f}"
            )
            lines.append("fill")
            lines.append("fillcolor 0.05 0.05 0.08 1.0")
            for k in range(3):
                lines.append(f"glyph {r.choice(ids)} {x + 4 + 12 * k:.2f} {y + 12:.2f}")
            lines.append("endlayer")
            lines.append("restore")
    lines.append("endlayer")


def main():
    glyphSource, out = sys.argv[1:3]
    ids = glyphsOf(glyphSource)
    rng = random.Random(20261223)
    lines = []

    lines.append("scene bench/shapes1080 1920 1080 alpha")
    for k in range(300):
        shape(lines, rng, 1920, 1080, 120)

    lines.append("scene bench/shapes4k 3840 2160 alpha")
    for k in range(30):
        shape(lines, rng, 3840, 2160, 1400)
    for k in range(200):
        shape(lines, rng, 3840, 2160, 60)

    page(lines, ids, "bench/page/plain", 0)
    page(lines, ids, "bench/page/smooth", 1)
    colorPage(lines, ids, "bench/colorpage/plain", 0)
    colorPage(lines, ids, "bench/colorpage/smooth", 1)
    clipCards(lines, ids, "bench/clipcards")
    gradientCards(lines, "bench/gradientcards")
    thinLines(lines, "bench/thinlines")
    shadows(lines, "bench/shadow")
    layerCards(lines, ids, "bench/layercards")
    shadowCards(lines, "bench/shadowcards")
    shadowGradients(lines, "bench/shadowgradients")
    open(out, "w").write("\n".join(lines) + "\n")


main()
