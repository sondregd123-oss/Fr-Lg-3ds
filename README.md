# FireRed 3DS

A native Nintendo 3DS port of Pokémon FireRed, built on the
[pret/pokefirered](https://github.com/pret/pokefirered) decompilation and
adapted from [Emerald 3DS](https://github.com/ZallaxDev/emerald-3ds) by Zallax
and contributors.

**Status:** the game runs with buttons, sound and saving. The world fills the
whole 400x240 top screen, where the GBA shows 240x160 of it; battles and menus are
shown one and a half times their size. The bottom screen is a touch menu in the style
of Emerald 3DS, in battles too. Optional, and off at
first: day and night, a faster game, wild Pokémon that can be seen, the
physical/special split, IVs and EVs, and more. See `3ds_port/README.md` for what
works and what does not.

This repository holds only the port: its patches to the decompilation, the
3DS backend and the tools. It contains no game content.

| Path | What |
|---|---|
| `upstream.lock` | The pinned pret/pokefirered and agbcc commits |
| `patches/pokefirered/` | The port's changes to the decompilation, applied in order |
| `3ds_port/` | The 3DS backend |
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
python tools/bootstrap.py --make     # also builds the game: 3ds_port/pokefirered_3ds.3dsx
python tools/bootstrap.py --clean    # start again from the pinned commit
```

To check the unpatched baseline still rebuilds the original ROM, install
agbcc into `build/upstream` (`./install.sh <path>` from a pret/agbcc build)
and run `make compare` there.

## Licence

The port's own work is CC BY-NC-SA 4.0 (`LICENSE-PORT.md`); see `NOTICE.md`
for the decompilation, Emerald 3DS and other components.
