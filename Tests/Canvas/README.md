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
A `zones/<font>` record may also hold the lines `fit 2` and `knotWidth <em
fraction>` for the second fit; the recordings have neither, so the
`secondFit...` cases add them for Helvetica, Times, Menlo and Geneva, whose
unsmoothed scenes the `firstFit...` cases replay without them. The
`smoothedSecondFit...` cases replay the smoothed scenes of the same fonts both
ways: as a whole without the lines, then size by size with them.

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
colour arithmetic. A scene replays `fillcolor`, `alpha`, `blend` 0 to 27, and
`linear` and `radial` gradients, and layers (`layer`, `layerrect x y w h`,
`endlayer`), and `shadow dx dy blur r g b a`; `text` is unsupported, as is a
`layerrect` under a CTM.

The shadow cases (`Canvas/Shadow/...`) replay `s1-probe1` (seed 24062) and
`s1-heldout1` (seed 770311, recorded after the last code change) from
`EACP_CANVAS_HELDOUT_DIR`, both from `Oracle/MakeShadowScenes.py`: 60 scenes a
mode, compared where the coverage of the shape and the clip matches, and 300
scenes of whole-pixel rects under changing state. The left out pixels are
counted and bounded too. The state scenes leave out `clear`, where CoreGraphics
casts or not depending on something not yet understood; the 60 `clear` scenes
stay in. What the state scenes' own differences (630 of 1,228,800 pixels held
out, by up to 6) come from is not isolated; one remains with its shadow removed.

`imageProbe` and `imageHeldOut` replay `s2-probe1` (seed 31177) and
`s2-heldout1` (seed 902417, recorded after the last code change), written by the
same script with `images` after the seed: 40 layers and 40 gradients with
shadows a mode, compared as above, and 300 scenes each of nested layers with
shadows, clips and unbalanced saves, without and with gradients. The nested
scenes are compared whole. Of the 70 held-out ones that differ, 63 first differ
at a fill's own shadow or at a gradient, the other 7 where a layer lands, those
by 1. `bytesOfALinearGradient`, `bytesOfARadialGradient` and
`bytesOfALayerOnAnOpaqueBitmap` hold recorded bytes and need no recordings.

The image cases (`Canvas/Image/...`) replay `i1-probe1` (seed 52001) and
`i1-heldout1` (seed 640093, recorded after the last code change and bounded at
its first run) from `EACP_CANVAS_HELDOUT_DIR`, both from
`Oracle/MakeImageScenes.py`, compared where the clip's coverage matches. `noise w
h seed opaque`, `ramp w h` or `pixels w h rrggbbaa...` sets the current image,
the first two computed alike by the oracle and `Common.h`; `interpolation n`
takes `CGInterpolationQuality`'s number and `image x y w h` draws, under the `ctm`
in force. `ComputeColorCanvas` cases
skip image scenes. The groups are whole-pixel destinations, sides between
pixels, sides at multiples of 1/256, sides under 2 pixels, and larger images.
`probeRatios`, `probeHalves` and their held-out twins replay `i2-probe1` (seed
52117) and `i2-heldout1` (seed 731906, recorded after the last code change),
written with `ratios` after the seed: 600 scenes at exact ratios such as a half,
and 16 larger ones halved. `...TiesOfHalves` hold values and need no recordings.
`probeMedium`, `probeHigh` and their held-out twins replay `i3-probe1` (seed
53003) and `i3-heldout1` (seed 918273, recorded after the last code change),
written with `reductions` after the seed: for each quality 840 scenes at whole
pixels, 300 between pixels and 10 larger ones. `bytesOfMedium`, `bytesOfHigh`,
`highCentreBetweenTwoSamples` and `oneAxisReducedTheOtherEnlarged` hold recorded
bytes, and `weightsAreTheSameEverywhere` a hash of the weights of some 15,000
reductions; none needs recordings.
`probeRotated`, `probeSheared`, `probeMirrored`, `probeQuarterTurns`,
`probeThinRotated` and their held-out twins replay `i4-probe1` (seed 54001) and
`i4-heldout2` (seed 908171, recorded after the last code change and bounded at its
first run), written with `transforms` after the seed: for each quality 168 scenes
of each kind, and 84 with a side under 2 pixels. Each prints three lines a quality:
the pixels outside the images, which have to be exact, those inside, and those a
side cuts through. The `bytesOf...` cases of rotated, sheared, mirrored and turned
images hold recorded bytes.

The image shadow cases (`Canvas/ImageShadow/...`) replay `s3-probe1` (seed 55001)
from `EACP_CANVAS_HELDOUT_DIR`, written by `Oracle/MakeImageScenes.py` with
`shadows` after the seed: one upright image a scene, under a shadow, clips, every
mode and global alphas, compared where the clip's coverage matches. `probeWhole`,
`probeBetween` and `probeReduced` have 40 scenes a mode each: whole-pixel
destinations and sides between pixels at default, none and low, and medium and high.
`probeThin` has 150 with a side under 2 pixels, `probeCovering` 150 of unscaled
images between pixels that cover all that casts. It is a development set, bounded at
what was measured: 0, 136, 509, 1,345 and 4,011 pixels differ, in 0, 5, 20, 45 and 8
scenes. They are the shadow's and the image's own.

`probeRotated`, `probeSheared`, `probeMirrored` and `probeQuarterTurns` of the same
cases replay `s4-probe1` (seed 56001), written with `shadows transforms` after the
seed: 2,988 scenes at any quality. Each kind has 12 scenes a mode over the unit
square, all of the placement in the transform, and 12 over other rectangles, bounded
apart. `probeThinRotated` has 150 with a side under 2 pixels, `probeCoveringTurned`
150 of large unscaled images, mirrored or turned, between pixels. Also a development
set. "Without" is the same scenes recorded and replayed without their shadows, whose
misses the image drawn over the shadow keeps:

| Group | Scenes that differ | Pixels | Worst | Without: scenes | Pixels | Worst |
|---|---|---|---|---|---|---|
| Rotated, unit square | 36 of 336 | 580 | 43 | 40 | 301 | 43 |
| Rotated, other | 36 of 336 | 69 | 33 | 35 | 49 | 33 |
| Sheared, unit square | 40 of 336 | 334 | 185 | 39 | 198 | 185 |
| Sheared, other | 27 of 336 | 245 | 159 | 31 | 188 | 159 |
| Mirrored, unit square | 5 of 336 | 3,213 | 14 | 7 | 3,321 | 252 |
| Mirrored, other | 3 of 336 | 118 | 170 | 5 | 183 | 170 |
| Turned, unit square | 2 of 336 | 24 | 1 | 3 | 84 | 51 |
| Turned, other | 6 of 336 | 71 | 251 | 4 | 65 | 251 |
| A side under 2 pixels | 76 of 150 | 3,624 | 205 | 73 | 1,907 | 205 |
| Large, unscaled | 4 of 150 | 2,292 | 16 | 0 | 0 | 0 |

The `heldOut...` twins of both replay `s3-heldout1` (seed 661207) and `s4-heldout1`
(seed 662311), with the same scenes a kind, recorded after the last code change and
bounded at their first run. What makes these scenes differ has not been looked into:

| Group | Scenes that differ, development | Held out | Pixels, development | Held out | Worst, development | Held out |
|---|---|---|---|---|---|---|
| Whole pixels | 0 of 1,120 | 2 | 0 | 30 | 0 | 84 |
| Between pixels | 5 of 1,120 | 3 | 136 | 103 | 148 | 183 |
| Reduced | 20 of 1,120 | 21 | 509 | 675 | 6 | 50 |
| Thin | 45 of 150 | 44 | 1,345 | 1,635 | 200 | 147 |
| Covering | 8 of 150 | 13 | 4,011 | 12,739 | 13 | 236 |
| Rotated, unit square | 36 of 336 | 54 | 580 | 194 | 43 | 210 |
| Rotated, other | 36 of 336 | 34 | 69 | 66 | 33 | 46 |
| Sheared, unit square | 40 of 336 | 31 | 334 | 161 | 185 | 220 |
| Sheared, other | 27 of 336 | 32 | 245 | 245 | 159 | 253 |
| Mirrored, unit square | 5 of 336 | 3 | 3,213 | 86 | 14 | 97 |
| Mirrored, other | 3 of 336 | 1 | 118 | 9 | 170 | 1 |
| Turned, unit square | 2 of 336 | 4 | 24 | 52 | 1 | 85 |
| Turned, other | 6 of 336 | 4 | 71 | 184 | 251 | 255 |
| A side under 2 pixels | 76 of 150 | 82 | 3,624 | 6,732 | 205 | 231 |
| Large, unscaled | 4 of 150 | 6 | 2,292 | 3,562 | 16 | 5 |

The `bytesOf...` cases and `bytesBetweenPixels`, `bytesAtWholePixels` hold recorded
bytes of the shadow, and `farOffsets`, `keepsTheRowAboveTheClip` and `castsWithoutFartherRows`, the last two on
the rows cropped away, need no recordings either.

The layer cases (`Canvas/Layer/...`) also replay `l1-probe1` (every mode,
seed 40961, exact) and `l1-heldout2` (random nested layers, and gradients in
layers, seed 418853) from `EACP_CANVAS_HELDOUT_DIR`, both from
`Oracle/MakeLayerScenes.py`. `heldOut` compares the pixels where the coverage of
every paint and of every layer landing matches the `lhcov/...` scenes, which
draw each alone through the same clips and layers. All 28 modes must be exact
there, at 99% or more of each mode's 92,160 pixels; 2,679 pixels of the
`lhcov/...` scenes differ, those by more than 2 levels all in smoothed glyphs.
`heldOutGradients` allows the 2 pixels of 819,200 that differ, by 2 levels at
most; both differ without the layer too.

The blend cases (`Canvas/Blend/...`) cover modes 1 to 15 and 18 to 27, in
`rgba` and `opaque` scenes. `bytesOfEveryMode`, `limitsOfTheSeparableModes`,
`limitsOfTheHslModes`, `invisibleInkKeepsTheBytes`, `bytesOfAShading` and
`uncoveredPixelsKeepTheirBytes` hold recorded bytes and need no recordings.
`probe` and `heldOut` read `b1-probe2` (seed 5150) and `b1-heldout1` (seed
86028) from `EACP_CANVAS_HELDOUT_DIR`, written by
`Oracle/MakeBlendScenes.py probe|heldout`; `separableProbe` and
`separableHeldOut` read `b2-probe1` (seed 6174) and `b2-heldout1` (seed
73939), written with the modes `1 11` after the seed; `hslProbe` and
`hslHeldOut` read `b3-probe1` (seed 8117) and `b3-heldout1` (seed 60417),
written with `12 15`. The held-out ones were
recorded after the rules were fixed. The probe has one paint per pixel or scene: full and partial
coverage, global alpha, rect and ellipse clips, spans, shapes and glyphs. The
held-out scenes draw one to three overlapping paints. Each compares the pixels
whose coverage matches the `bpcov/...` or `hbcov/...` scenes, and must be
exact. `probeGradients`, `heldOutGradients`, `separableProbeGradients`,
`separableHeldOutGradients`, `hslProbeGradients` and `hslHeldOutGradients` replay the same files' gradients whole, half of
them under an ellipse clip, within the count measured per mode. The rules of
modes 18 to 27 were read from `b1-probe1`, a larger probe of the same kinds.
Those of modes 1 to 11 were read from sweeps of single pixels, among them every
pair of an opaque source and destination channel, and `b2-probe1` was recorded
after them. Those of modes 12 to 15 were read from sweeps of random pixels, and
`b3-probe1` was recorded after them. Saturation stretches a small difference
between channels, so where a gradient's colour is a level off, that mode's
result can be many levels off.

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
`Canvas/Gradient/Clips/...` replay `g3-clips1`, from
`Oracle/MakeGradientClipScenes.py` (seed 5150, 800 scenes): gradients under
one clip or two or three, compared where the clip's coverage matches. It was
recorded after the clip box rule and bounded at its first run.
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
and `fillRect`.

The blend cases cover all 28 modes. The `BlendArithmetic` cases
(`ComputeBlendTests.cpp`) run `runBlendArithmetic` against `Canvas::blend`: in
every mode each combination of channels and alphas from 0, 1, 2, 127, 128, 254
and 255 at six coverages, colours above their alpha included, and random
premultiplied pixels; the full ones add every pair of opaque channel values
and every pair of alphas. The `ShadingArithmetic` cases run
`runShadingArithmetic` against `Canvas::blendShading` on the same edges and
pixels over global alphas too, the full ones over every global alpha at every
coverage. The `BlendScenes` cases draw the scenes of
`b1-probe2`, `b1-heldout1`, `b2-probe1`, `b2-heldout1`, `b3-probe1` and
`b3-heldout1`, and the `RandomBlends` cases random scenes like those of
`RandomColors` in every mode, with thin and wide strokes and linear and radial
gradients. The `BlendGradients` cases draw every scene with a gradient of the
`b1-gradprobe-`, `b1-`, `b2-`, `b3-` and `g3-clips1` recordings, none left out
(every 16th in the quick executor case, every 4th in the quick device one). An
`opaque` scene with layers or in a mode beyond normal, copy and clear is compared
with a `ColorCanvas` that keeps its alpha.

The layer cases cover `ComputeColorCanvas`'s transparency layers. The
`LayerArithmetic` cases run `runLayerArithmetic` against `Canvas::blendLayer`, and
against `Canvas::blendShading` below alpha 1, in every mode on the pixels of
`BlendArithmetic`; the full ones add every pair of channel values under five pairs
of alphas, and `destinationAtop` runs with hard and with soft clip edges. The
`LayerScenes` cases draw every scene of `l1-probe1` and `l1-heldout2`. The
`RandomLayers` cases (`ComputeLayerTests.cpp`) make the same seeded random calls on
both canvases, up to 80 pixels a side: layers up to 5 deep with and without rects,
some empty or off the canvas, saves and restores in any order, clips, fills,
strokes, glyphs and gradients inside them, some layers left open. A fortieth as
many run again at limits of 4096 units a submission and few clip slots.
`quick/layersShareABatch` checks that 40 layers take one submission.

The shadow cases cover `ComputeColorCanvas`'s shadows. `quick/executorShadowKernels`
and `quick/deviceShadowKernels` (`ComputeShadowTests.cpp`) run `runShadow` against
`castShadow` on random coverage at radii 0, 1, 2, 20, 60 and 199. The `ShadowScenes`
cases draw every scene of `s1-probe1`, `s1-heldout1`, `s2-probe1` and `s2-heldout1`
but 5 and 10 of the last two, whose radial gradients need `RadialField::at` (their
circles all but touch): 14 are refused without their shadows too, the other for the
size of the layer its shadow grows. The
`ShadowedGradients` cases draw both kinds of gradient with every rule for the dither
columns, on the canvas and in a layer, at offsets that put the dither tile outside
the bitmap. The `RandomShadows` cases
(`ComputeLayerTests.cpp`) are those of `RandomLayers` with shadows set, changed and
cleared at random, up to 0.6 of the canvas away and with blurs up to 45, the tight
runs at 65536 units a submission. The
`SplitBlur` cases check that a blur of 199 stays within `submissionFuel`,
the `DistantShadows` cases draw at offsets whose shape box would exceed 2^26 pixels,
and `quick/shadowsShareABatch` checks that twelve shadows add no submission,
`quick/shadowedGradientRefusals` that a refused gradient casts nothing, and `quick/farShadowThrows` the
widest box.

The image cases of `ComputeColorCanvas` (`ComputeImageTests.cpp`) draw on both
canvases: `ImagePlacement` whole, fractional, scaled, tiny and cropped
destinations, `ImageNeighbours` the mixing of neighbours (enlarged, fractional, exact
half and far reduced images, rows cropped by a clip and sources partly outside it),
`ImageTransforms` rotated, sheared, mirrored and turned images at every quality (scaled
up, down and not at all, thinner than a pixel, larger than the canvas, beside it and
nearly degenerate, opaque and translucent, unclipped, cropped and through an ellipse),
at the default limits and at 4096 units a submission, `ImageBlends` every mode, whole,
scaled, rotated and half turned, with and without mixing, at two alphas and through a
soft clip, `ImageClips` rect and path clips inside and outside layers, upright and
rotated,
`ImageReductions` images that `medium` and `high` average down first (halved, to a
third, by no whole number, along one axis, to one or two samples and from 70,000,
opaque and translucent, unclipped, cropped and through an ellipse), at the default
limits and at 4096 units a submission, `LargeImage` two over more than 2^21 pixels,
two reductions of one and one rotated, also in submissions of 2^20 units, and
`RandomImages` random clips, layers, saves and images at every quality, half of them
transformed, an eighth of the scenes at limits of
4096 units a submission (40 quick scenes on the executor and 120 on the GPU, 600 and
3000 in full, those on the GPU in `deviceRandomImagesPart1` to `Part4`). The full
`ImageNeighbours` (338 scenes), `ImageReductions` (360), `ImageTransforms` (1441) and
`ImageClips` (432) are nightly; their `quick/` cases draw 146, 60, 121 and 72 of the
same scenes, which the `isQuick...` functions pick so that every two values of
different dimensions (placing, quality, clip, opacity, limits...) still meet in one.
`ImageShadowCrops` draws shadowed images so enlarged that rows are
cropped around the clip, which must keep those of the box grown for the shadow.
`ImageRefusals` checks each refusal and that the canvas stays as it
was, and `quick/imagesShareABatch` that 40 images, half of them reduced, take one
submission.

The `NestedClips` cases draw random 48×40 scenes of clips,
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
`23`) and of `b1-`, `b2-` and `b3-heldout1`, whose gradients are in the modes
beyond the basic three, on `ColorCanvas`, draw each gradient also with
`GradientRenderer` from the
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
stroke, chart polylines of 600 points, dashed lines, cubics and ellipses, and
`bench/layercards`, 720 cards each a transparency layer inside a page-wide one, and
`bench/shadowcards`, 96 cards with shadows of blur 4 to 24, a quarter of them layers,
and `bench/shadowgradients`, 24 clipped gradient cards with those shadows;
replay them with `gheldout2.bin`. On an M4 Max (Metal) the colour page takes
about 110 ms plain and 125 ms smoothed against 1.6 s on `ColorCanvas`, the
cards about 140 ms against 4.5 s, the gradient cards about 35 ms against
1.3 s, the thin lines about 250 ms against 670 ms, most of it the curves'
ribbons, and in a release build the layer cards about 100 ms against 120 ms.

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
