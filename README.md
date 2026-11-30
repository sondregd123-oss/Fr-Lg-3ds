# FireRed 3DS

A native Nintendo 3DS port of Pokémon FireRed, built on the
[pret/pokefirered](https://github.com/pret/pokefirered) decompilation and
adapted from [Emerald 3DS](https://github.com/ZallaxDev/emerald-3ds) by Zallax
and contributors.

**Status:** setup. The first goal is to boot to the title screen on the top
screen with working input, audio and saving.

This repository holds only the port: its patches to the decompilation, the
3DS backend and the tools. It contains no game content.

| Path | What |
|---|---|
| `upstream.lock` | The pinned pret/pokefirered and agbcc commits |
| `patches/pokefirered/` | The port's changes to the decompilation, applied in order |
| `3ds_port/` | The 3DS backend (to come) |
| `tools/bootstrap.py` | Builds a full tree: pinned upstream + patches + port |

## Requirements (Windows)

- MSYS2 at `C:\msys64`, used from the **MSYS2 UCRT64** shell, with
  `mingw-w64-ucrt-x86_64-gcc`, `mingw-w64-ucrt-x86_64-libpng`, `make`,
  `python` and `git`.
- devkitPro at `C:\devkitPro` with devkitARM and libctru. In the UCRT64 shell:

  ```sh
  export DEVKITPRO=/c/devkitPro
  export DEVKITARM=$DEVKITPRO/devkitARM
  export PATH=$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH
  ```

## Getting a tree

```sh
python tools/bootstrap.py            # pinned upstream + patches -> build/upstream
python tools/bootstrap.py --make     # also builds the decomp tools there
python tools/bootstrap.py --clean    # start again from the pinned commit
```

To check the unpatched baseline still rebuilds the original ROM, install
agbcc into `build/upstream` (`./install.sh <path>` from a pret/agbcc build)
and run `make compare` there.

## Licence

The port's own work is CC BY-NC-SA 4.0 (`LICENSE-PORT.md`); see `NOTICE.md`
for the decompilation, Emerald 3DS and other components.
