# Canvas

`CanvasOracle` draws a scene file with CoreGraphics and CoreText and records
the pixels and text layout, as the reference for other platforms.

```bash
python3 Tests/Canvas/Oracle/MakeScenes.py scenes.txt
CanvasOracle scenes.txt ThirdParty/DejaVu reference.bin
```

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
