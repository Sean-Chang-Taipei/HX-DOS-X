# `bake_ttf_font` — Open-Source TTF/OTF → HX-DOS-X `HXFNT1` Atlas Baker

Zero-dependency C++17 host tool powered by Public-Domain/MIT [`stb_truetype.h`](stb_truetype.h).
Converts open-source TrueType/OpenType fonts (such as **Iansui 芫荽** or **Cubic 11 俐方體11號**, both SIL OFL 1.1)
into 8.3-compatible multi-page `256×256` alpha glyph atlases (`.HXF`) consumed by
[`Include/hxdosx/font_atlas.h`](../../Include/hxdosx/font_atlas.h).

> **Note:** Never commit `.TTF`/`.OTF` fonts or generated `.HXF`/`.BMP` artifacts to this repository.

## Build (Windows `llvm-mingw`, out-of-source)

```powershell
clang++ -std=c++17 -O2 -static tools/bake_ttf_font/bake_ttf_font.cpp -o build/dos_test/bake_ttf_font.exe
```

## Usage

```powershell
# Self-test synthetic atlas (ASCII + 中文測試)
./build/dos_test/bake_ttf_font.exe --make-test-font build/dos_test/TESTFONT.HXF

# Full Traditional Chinese / CJK 16px atlas (256x256 pages, Voodoo2/NV11 safe)
./build/dos_test/bake_ttf_font.exe Iansui-Regular.ttf IAN16.HXF --size 16 --page-size 256 --charset cjk-full --preview preview16.bmp

# Compact 24px title font (ASCII + Kana + Bopomofo + custom UTF-8 text file)
./build/dos_test/bake_ttf_font.exe Iansui-Regular.ttf IAN24.HXF --size 24 --charset cjk-basic --text-file demo.txt

# Crisp monochrome pixel font (Cubic 11: unitsPerEm=1200, 1 logical px = 100 units)
# Native 1x (12px) on exact em grid:
./build/dos_test/bake_ttf_font.exe Cubic_11.ttf CUB12.HXF --em-scale --size 12 --mono --charset cjk-basic --text-file demo.txt --sample-bmp cub12.bmp
# Exact 2x integer upscale (24px) with crisp 2x2 pixel blocks:
./build/dos_test/bake_ttf_font.exe Cubic_11.ttf CUB24.HXF --em-scale --size 12 --mono --pixel-scale 2 --charset cjk-basic --text-file demo.txt --sample-bmp cub24.bmp
```

## Options

- `--size <N>`: Base rasterization size in pixels (`8..64`, default `16`).
- `--page-size <N>`: Atlas page dimension (`128..1024`, default `256` for Voodoo2/NV11 safety).
- `--em-scale`: Map `unitsPerEm` directly to `--size` (`stbtt_ScaleForMappingEmToPixels`) instead of `ascent - descent` (`stbtt_ScaleForPixelHeight`). Essential for bitmap/pixel fonts like `Cubic_11.ttf`.
- `--pixel-scale <N>`: Nearest-neighbor integer upscale (`1..4`, default `1`) applied after rasterization and mono thresholding/border trimming.
- `--mono`: Threshold glyph coverage at `>= 128` and trim blank outer border rows/columns.
- `--charset ascii|cjk-basic|cjk-full`: Predefined Unicode character sets.
- `--range HEX-HEX`: Add an extra inclusive Unicode range (repeatable).
- `--text-file <utf8.txt>`: Add every codepoint found in a UTF-8 file.
- `--preview <out.bmp>`: Save Page 0 atlas as a 24-bit grayscale BMP.
- `--sample-bmp <out.bmp>`: Render a 640×160 dark-blue sample sheet using the baked `.HXF` font for quick visual verification.
