# Canvas

`CanvasOracle` draws a scene file with CoreGraphics and CoreText and records
the pixels and text layout, as the reference for other platforms.

```bash
python3 Tests/Canvas/Oracle/MakeScenes.py scenes.txt
CanvasOracle scenes.txt ThirdParty/DejaVu reference.bin
```

## CanvasTests

`CanvasTests` replays the alpha scenes with `eacp-canvas` and compares every
pixel. The recordings stay outside the repository: point the cache variables,
or the environment variables of the same names, at them.

```bash
cmake -B build -DEACP_CANVAS_REFERENCE_DIR=/path/to/oracle \
      -DEACP_CANVAS_HELDOUT_DIR=/path/to/heldout
EACP_CANVAS_REFERENCE_DIR=/path/to/oracle build/Tests/Canvas/CanvasTests
```

`EACP_CANVAS_REFERENCE_DIR` holds `scenes.txt` and `reference.bin`;
`EACP_CANVAS_HELDOUT_DIR` holds `heldout2.txt` and `heldout2.bin`, and the
glyph set `gheldout2.txt` and `gheldout2.bin`. A case
without its data prints `[SKIPPED]`, which CTest reports as skipped. A group
labelled `[exact]` must match every pixel; one labelled `[approximate]` must
stay within the differing-pixel count and worst difference measured for it,
and says why it differs.

Glyphs replay from the `outline/<glyph>` records of the same recording (or
`outline/<font file>/<glyph>`), when subpixel positioning is on and the ink
is opaque. A `zones/<font>` record (`zoneinfo zones/<font>` after the font
command) gives the font's zones, so glyphs of that font are grid-fitted at
fitted sizes; without one they are not. `fontnamed <PostScript name> <size>`
selects an installed font by name.

The fitted cases (`Canvas/Fitted/...`) read these from
`EACP_CANVAS_HELDOUT_DIR`: `h-zones-dejavu.bin` (DejaVu Sans's zones, added to
the reference glyphs and `gheldout2`), `h-box1.txt`/`.bin` (boxes of a
synthesized font at every fitted size) and `h-heldout2.txt`/`.bin` (fonts not
used to work out the fit). Their fonts are symlinks in `hfonts/` beside them.

The cubic cases (`Canvas/Cubic/...`) read, from the same directory,
`h-cubicfit.txt`/`.bin` (synthesized CFF fonts, each glyph a few cubics, in
`hfonts/`), LibreBodoni's scenes of `h-unfit2` and `h-cubic1-bylevel.bin`
(CFF fonts not used to work out the flattening, at 19 pixels and up and at
10 to 18 points under a 2x CTM). Its scenes replay from
`h-cubic1-bylevel-replay.txt`, which draws the 2x scenes at twice the size
without the CTM, as CoreText draws them identically.

The colour cases (`Canvas/Color/...`) replay `rgba` and `opaque` scenes with
`ColorCanvas`: the `blend/...` scenes of the reference recording (normal,
clear and copy), and from `EACP_CANVAS_HELDOUT_DIR` `c-fitted2.txt`/`.bin`,
the sweeps the colour rules were read from, and `c-heldout2.txt`/`.bin`,
random scenes recorded afterwards. Both come from `Oracle/MakeColorScenes.py`
(`fitted`, and `heldout` with seed 7319), and draw DejaVu Sans from
`ThirdParty/DejaVu`. Each held-out colour scene `hc/...` has one alpha scene
`hcov/.../<k>` per fill or glyph; the `exactCoverage` cases compare only the pixels
where `ColorCanvas`'s coverage matches every one of them, which isolates the
colour arithmetic. A scene replays `fillcolor`, `alpha` and `blend` 0, 16 and
17, and `linear` and `radial` gradients; other blend modes, shadows, layers
and `text` are unsupported.

The stroke cases (`Canvas/Stroke/...`) replay the `stroke/...` scenes of the
reference recording and, from `EACP_CANVAS_HELDOUT_DIR`, `s-probe1` to
`s-probe10` (`.txt`/`.bin`), the sweeps the stroke rules were read from
(`s-probe7` to `s-probe9` thin lines: sub-pixel position, slope, ends,
widths, overlaps and joints; `s-probe10` offset curves by width and
curvature), and
`s-heldout2`, random strokes recorded afterwards by
`Oracle/MakeStrokeScenes.py` with seed 31337: polylines, closed polygons,
curves, rects, ellipses and rounded rects, dashes, transforms, and colour
through clips. Beside the pixels they compare outlines: `strokeinfo name
width cap join limit` records `CGPathCreateCopyByStrokingPath`'s outline of
the path, `strokedinfo name` the one the current stroke state gives (in user
space under a transform), and `dashinfo name phase count lengths...`
`CGPathCreateCopyByDashingPath`'s dashes. An outline group labelled `[exact]`
must have the same elements with every point within 1e-9; an `[approximate]`
one keeps as many the same as measured, and its largest distance between the
flattened outlines within the measured bound. A scene replays `width`, `cap`,
`join`, `miter`, `dash`, `ctm`, `strokecolor`, `stroke` and `strokedfill`
(the stroke's outline filled); `arc` and `arcto` are unsupported.

The gradient cases (`Canvas/Gradient/...`) replay `linear` and `radial`
scenes with `ColorCanvas`, from `EACP_CANVAS_HELDOUT_DIR`: `g2-probe1` to
`g2-probe23` (`.txt`/`.bin`), the sweeps the gradient rules were read from
(ramp lengths, value levels, dither phase, options, angles, stops, global
alpha, blending, transforms, clips, radial geometries, bitmap size and split
drawing, degenerate gradients, bounds and lengths under transforms, gradients
from a point under each kind of transform, nested circles across and off the
bitmap, near ties and exact ends, copy, and tile origins just short of a whole
pixel), and random gradients from `Oracle/MakeGradientScenes.py`:
`g2-heldout1` (seed 90210), recorded after the rules of 2e51f0ed,
`g2-heldout2` (seed 4242), recorded after the rules of 7480e0cd, and
`g2-heldout3` (seed 271828), recorded after the rules of e87c9092. The rules
changed after each of the three had been studied, so none is held out for the
current rules; they are bounded at their current results like the probes.
`g2-heldout4` (seed 161803), recorded after the rules of 3d636b5b and
bounded at its first run, is the held-out set for the current rules.
`linear x0 y0 x1 y1 options count stops...` and `radial x0 y0 r0 x1 y1 r1
options count stops...` draw a gradient, each stop `location red green blue
alpha`; options 1 extends before the start, 2 after the end. A scene replays
`ctm` for gradients as their transform.

The coverage cases (`Canvas/Coverage/...`) need no recordings. They compare
`accumulateCoverage`, byte for byte, with `ReferenceCoverage.h`, which tests
every pair of pieces and sorts every piece in every slab, on random shapes from
fixed seeds, and print how many rows had crossings or ties.
`EACP_CANVAS_COVERAGE_SEEDS="first count"` runs other seeds, for a longer run
split over processes. `Canvas/Coverage/tiedPiecesDrawTheSameEverywhere`, and
`Canvas/Compute/executorTiedPieces` and `deviceTiedPieces` on the compute
canvas, draw the four scenes of `TiedScenes.h`, whose pieces tie on everything
but their order in the row, and check each against a hash taken once: a fan,
copies of one contour, edges 1/4096 pixel apart and a pencil of long lines
(too wide for the compute canvas). Each drew other bytes under one of libc++,
libstdc++ and the MSVC library while ties went to `std::sort`.

The bad-input cases (`Canvas/BadInput/...`, and
`Canvas/Compute/executorBadInput` and `deviceBadInput`) need no recordings
either. Each scene of `BadInputScenes.h` draws NaN, infinite, far or absurd
input, then a small square, and must draw the same bytes as its equivalent of
good input, often nothing but the square (`Lib/eacp/Canvas/README.md`, "Bad
input"); the compute canvas must draw what eacp-canvas draws for the
equivalent. `Canvas/BadInput/dashesEnd` dashes and strokes with patterns that
once ran without end or exhausted memory on a thread of its own, and fails
when one takes more than 20 s rather than hanging the suite.
`Canvas/BadInput/hairlineCentreOfAnyColumn` checks a thin line's centre in
every column against exact 64-bit arithmetic, and `wideThinLines` and
`Canvas/Compute/executorWideThinLines` and `deviceWideThinLines` (nightly:
about 2 GB) draw a thin line across 524287 columns and down 524287 rows, to
their last pixel and the same on both canvases.

`CanvasReplay scenes.txt records.bin ...` prints, per scene, an FNV-1a hash of
the replayed pixels and how many differ from the recording (`--diff` lists
them), so two machines or builds compare by their output alone. `--outlines`
prints, per outline record, `same` or `differs` and the largest distance;
`--outline name` also prints `eacp-canvas`'s outline of that record.
`CanvasComputeTests` and `CanvasComputeReplay executor|device ...`, built with
`EACP_HAS_GPU`, do the same for `eacp-canvas-gpu`'s kernels against
`eacp-canvas`, byte for byte (`Lib/eacp/CanvasGPU/README.md`); the device cases
print `[SKIPPED]` with no adapter. On D3D12, `EACP_CANVAS_DXC_DIRECTORY` (the
folder holding `dxcompiler.dll`) has `CanvasComputeReplay` compile through DXC
in place of FXC. `EACP_CANVAS_THREAD_FUEL` and `EACP_CANVAS_SUBMISSION_FUEL` set
its `CoverageLimits`; it prints how many submissions each slow scene took and
the largest fuel and longest time of one submission. The `BoundedAdversarial`
cases draw rows whose every pair of steep pieces crosses, and `WideShapes`
edges and curves across canvases up to 6200 pixels wide, and check both the
pixels and that no thread or submission spent more than its limits allow; the
executor cases need no GPU. The colour cases (`...Color...`) draw the `rgba`
and `opaque` scenes `ColorCanvas` replays, from `scenes.txt`, `c-fitted2` and
`c-heldout2`, on `ComputeColorCanvas` and compare the bytes with
`ColorCanvas`'s; the `RandomColors` cases draw random scenes of many
overlapping translucent and opaque fills in one batch, with normal, copy and
clear, global alpha, box, rect and general clips under `save` and `restore`,
and `fillRect`. The `NestedClips` cases draw random 48×40 scenes of clips,
fills, `fillRect`s and colours under `save` nested up to 12 deep, alpha and
colour, with 1, 2, 3 and the default number of clip slots: every budget must
match the CPU, the small ones must read saved clips back and the default must
not. The `StrokeHeldOut` cases draw `s-heldout2`, alpha and colour;
strokes in `scenes.txt` are among the reference cases. Every scene must be
drawn: one the compute canvas refuses is counted on a `[skipped scenes]` line
with the first such scene's name, and fails the case. The `ThinStrokes` cases
draw random 64×48 scenes of strokes at most a pixel wide (lines, polylines,
curves, ellipses, dashes, every cap and join, under clips), alpha
and colour, at the default limits and on a subset at small ones whose
hairline buffer forces bands of a few rows; the `ThinAdversarial` cases draw
a tangle of 20,000 overlapping segments and one segment drawn 5,000 times,
about 200,000 dashes on a 2000×40 canvas, and long lines, curves and an
ellipse leaving a 2040-pixel-wide canvas, and check the bytes and that no
submission spent more than `submissionFuel`. The `GradientScenes` cases
replay the `rgba` and `opaque` scenes of the g2- recordings on
`ComputeColorCanvas`: none may be refused, and every one must match
`ColorCanvas`.

The gradient cases (`ComputeGradientTests.cpp`) check `GradientKernels.h`.
`quick/executorGradientArithmetic` and `quick/deviceGradientArithmetic` run
20,000 random and extreme cases of each helper (the affine value,
`Wx^2 + Wy^2 - S^2`, the square root, the quotient, the division) against
`RadialGradientCells::Affine::at`, `roundedSquareRoot`, `roundedQuotient`, C++
division and 128-bit sums from 32-bit limbs. `executorGradients` and
`deviceGradients` replay every `rgba` and `opaque` scene of the g2-
recordings in `EACP_CANVAS_HELDOUT_DIR` (`g2-heldout1` to `4`, `g2-probe1` to
`23`) on `ColorCanvas`, draw each gradient also with `GradientKernel` from the
same bitmap, clip, alpha and blend mode, and compare the bytes after every
gradient; a `[drawn]` line counts the draws by kind, columns, blend mode,
clip, extent and alpha, and an `[unsupported gradients]` line the refused
ones. `quick/gradientRefusals` checks what is refused and what draws nothing;
`deviceGradientTimings` times a full 1920 x 1080 linear and radial gradient
on the GPU and on `ColorCanvas` and compares them.

`CanvasComputeTests` has a quick set and a full set. The full set is every
case named `Canvas/Compute/<backend>...`; all but `deviceRandomShapes`,
`deviceReference` and `deviceGradientTimings` carry the CTest label
`nightly`. The quick set is those three
and the `Canvas/Compute/quick/...` cases, which run the same checks on a
sample: 8 of the 60 random scenes on the executor, every 8th reference scene
on the executor, every 4th scene of `heldout2` and of `gheldout2` on the GPU,
the adversarial rows with 16 slivers on the executor and 40 on the GPU (in
place of 48 and 120), 1 and 6 of the wide scenes (in place of 24 and 80), and
in colour 6 random scenes on the executor and 40 on the GPU (in place of 60
and 200), every 2nd reference colour scene, every 12th of `c-fitted2` and
every 8th of `c-heldout2` on the GPU, every 4th alpha and 2nd colour scene
of `s-heldout2` on the GPU, 6 colour nested-clip scenes on the executor and
40 on the GPU (in place of 40 alpha and 40 colour, and 200 and 200), every
16th g2- colour scene on the executor and every 4th on the GPU, 6 and 40
thin-stroke scenes on the executor and the GPU (in place of 40 and 200) and
the adversarial thin scenes on the GPU with the long lines 120 rows high (in
place of 1000).
The quick set takes about a minute in a debug build on an M4 Max, the full set
about eleven.

`CanvasComputeTests`, `CanvasComputeReplay` and `CanvasComputeBench` print the
adapter before drawing and abort when `EACP_CANVAS_REQUIRE_ADAPTER` names
another. When it names the Basic Render Driver they abort before any device is
made unless `EACP_D3D12_WARP` is true. `CanvasComputeTests` refuses an unknown
argument or one given twice (two `--test`s, say) rather than run more than
was asked; the replay and the bench stop with exit code 3 at the first error on
the device or when the device is no longer valid.

```bash
ctest --test-dir build -R '^Canvas/Compute/' -LE nightly   # quick set
ctest --test-dir build -R '^Canvas/Compute/'               # quick and full
ctest --test-dir build -R '^Canvas/Compute/' -L nightly    # full only
build/Tests/Canvas/CanvasComputeTests --test-group Canvas  # all, one process
```

`CanvasComputeBench executor|device repeats scenes.txt records.bin ...` times
each scene on `eacp-canvas` and on `ComputeCanvas` or, for `rgba` and `opaque`
scenes, `ComputeColorCanvas` (the median of `repeats`), says whether the bytes
are identical, and prints where the compute canvas spent its time
(`CoverageStatistics`) with the largest grant, thread use, submission bound
and use, and the longest submission. `Oracle/MakeBenchScenes.py gheldout2.txt
scenes.txt` writes its scenes: mixed shapes at 1080p and 4K, a page of 2,932
black glyphs plain and smoothed, and a colour page of 2,956 glyphs in five
colours over a background with translucent panels, and 720 cards each drawn
as `save`, a rect or rounded-rect clip, a filled rect, a translucent ellipse,
three glyphs and `restore`, over a page-wide linear gradient 720 cards each
clipped the same way and filled with a linear or a radial gradient, and
`bench/thinlines`, thin lines on 1080p: two grids of lines each its own
stroke, chart polylines of 600 points, dashed lines, cubics and ellipses;
replay them with `gheldout2.bin`. On an M4 Max (Metal) the colour page takes
about 110 ms plain and 125 ms smoothed against 1.6 s on `ColorCanvas`, the
cards about 140 ms against 4.5 s, the gradient cards about 240 ms against
1.3 s, and the thin lines about 250 ms against 670 ms, most of it the curves'
ribbons.

## Scene file

One command a line. `scene name width height format` starts a new bitmap, its
format `alpha`, `rgba` (premultiplied) or `opaque`; colours are sRGB. Path
commands (`m`, `l`, `q`, `c`, `z`, `rect`, `ellipse`, ...) build a path that
the next `fill`, `eofill`, `stroke`, `clip` or `eoclip` uses up. Coordinates
are CoreGraphics' own, y upwards. `MakeScenes.py` uses nearly every command.

## Reference file

The bytes `ECGO0001`, then records to the end of the file. A record is a
32-bit name length, the name, then 32-bit width, height, channel count and
byte count, then the bytes; integers are little-endian. Pixel rows run from
the top. A record of width 0 is text: a path's elements, or a font's or line's
measurements.
