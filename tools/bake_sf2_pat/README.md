# SoundFont 2.01 (`.SF2`) → GUS `GF1PATCH110` Offline Baker

Zero-dependency C++17 tool that converts open-source SoundFont 2.01 (`.SF2`) banks
into 8.3 FAT-compatible `GF1PATCH110` `.PAT` files and `GM.CFG` for `HX-DOS-X`
`SB16.DLL` (`hx_gus_pat.c`).

> **Note**: Never commit large `.SF2` files or generated `.PAT` banks into the repo.
> Keep downloaded SoundFonts and baked output directories outside the source tree.

## Build

**Windows (llvm-mingw `clang++`):**
```powershell
C:\dosdev\llvm-mingw-20251021-msvcrt-x86_64\bin\clang++.exe `
    -O2 -std=c++17 -static tools\bake_sf2_pat\bake_sf2_pat.cpp -o build\bake_sf2_pat.exe
```

**Linux / WSL2 (`g++`):**
```bash
g++ -O2 -std=c++17 tools/bake_sf2_pat/bake_sf2_pat.cpp -o /tmp/bake_sf2_pat
```

## Usage

```text
bake_sf2_pat <input.sf2> <out_dir> [--max-bytes 32000] [--max-rate 22050] [--max-splits 2]
bake_sf2_pat --make-test-sf2 <out.sf2>
```

Example:
```powershell
.\build\bake_sf2_pat.exe C:\refs\FluidR3_GM.sf2 D:\GM --max-bytes 32000 --max-rate 22050 --max-splits 2
```

Output layout (8.3 FAT compatible):
- `G000.PAT` .. `G127.PAT` — Bank 0 melodic presets (up to `--max-splits` zones per patch, max 4)
- `D027.PAT` .. `D087.PAT` — Bank 128 Preset 0 percussion keys
- `GM.CFG` — Timidity/GUS config file mapping GM programs and drum notes to `.PAT` names

## DOS Runtime Configuration

Point `HX-DOS-X` directly to the generated config (`HX_GM_CFG` takes priority over `ULTRADIR`):

```bat
SET HX_GM_CFG=C:\GM\GM.CFG
```

## Recommended Open-Source SoundFont Licenses

| SoundFont | License | Redistributable in DOS Retro Game SDK? |
| :--- | :--- | :--- |
| **FluidR3_GM** | **MIT License** | Yes (Recommended) — commercial/closed-source bundling allowed with copyright notice. |
| **GeneralUser GS** | **Custom Permissive v2.0** | Yes (with attribution; author notes legacy samples collected since 2000 lack a formal provenance audit). |
| **TimGM6mb** | **GPL-2.0** | Copyleft only — avoid as default SDK asset for non-GPL games. |
