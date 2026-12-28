# CM-32L → GUS `GF1PATCH110` Offline Baker

Offline tool that renders Roland CM-32L ROM voices via `libmt32emu` (`munt`) into
8.3 FAT-compatible `GF1PATCH110` `.PAT` files and `MT32.CFG` for `HX-DOS-X`
`SB16.DLL` (`hx_gus_pat.c` / `hx_gus_mt32.c`).

> **Note**: Never commit Roland ROMs or generated `.PAT` files into the repository.
> Keep them outside the repo (e.g. `C:\Coding\DOScode\refs\mt32-roms` and
> `C:\Coding\DOScode\refs\mt32-pat`).

## Build in WSL2 / Linux

```bash
git clone --depth 1 https://github.com/munt/munt.git /mnt/c/Coding/DOScode/refs/munt
cmake -S /mnt/c/Coding/DOScode/refs/munt/mt32emu -B /tmp/munt_build \
      -DCMAKE_BUILD_TYPE=Release -Dlibmt32emu_SHARED=OFF -Dlibmt32emu_C_INTERFACE=OFF
cmake --build /tmp/munt_build -j

g++ -O2 -std=c++17 \
    -I/tmp/munt_build/include \
    tools/bake_mt32_pat/bake_mt32_pat.cpp \
    /tmp/munt_build/libmt32emu.a \
    -o /tmp/bake_mt32_pat
```

## Usage

```bash
/tmp/bake_mt32_pat /mnt/c/Coding/DOScode/refs/mt32-roms /mnt/c/Coding/DOScode/refs/mt32-pat
```

Then point `HX-DOS-X` at the generated config on DOS:

```bat
SET HX_MT32_CFG=C:\MT32\MT32.CFG
```
(Or place the folder at `%ULTRADIR%\MT32\MT32.CFG`.)
