# Notices

This port combines its own code with the pret decompilation and code adapted
from Emerald 3DS. Each keeps its own terms; `LICENSE-PORT.md`
(CC BY-NC-SA 4.0) covers only the port's own work.

## Upstream decompilation

- **pret/pokefirered** — https://github.com/pret/pokefirered, pinned in
  `upstream.lock`. Fetched by `tools/bootstrap.py`, never vendored here. The
  repository does not state a licence; this port does not relicense it. The
  files in `patches/pokefirered/` carry the port's changes and, as patch
  context, lines of the upstream files they modify.
- **pret/agbcc** — https://github.com/pret/agbcc, used only to rebuild the
  original ROM for `make compare`.

## Code adapted from third parties

- **Emerald 3DS** by Zallax and contributors —
  https://github.com/ZallaxDev/emerald-3ds, revision pinned in
  `upstream.lock`, CC BY-NC-SA 4.0. The port's structure (game/native
  translation units, the PORT_BRIDGE boundary, the bootstrap and patch
  layout), the idea of a field view that fills the top screen, the optional settings
  (`patches/pokefirered/0009-optional-settings.patch` and
  `0010-more-optional-settings.patch`, with the colours of day and night and the list
  of wild Pokémon), the moves' categories (`3ds_port/src/3ds_move_categories.inc`, its
  `src/data/move_categories.h`, after the move data of PokeAPI, https://pokeapi.co), and the code of the files that say so in their header are adapted
  from it. Changes: retargeted from pokeemerald to pokefirered; features this
  port does not use (languages, voxel overworld, data pack) removed. The
  bottom screen's design, its icons (`3ds_port/src/3ds_bottom_art.h`) and its
  backdrop (`3ds_port/src/3ds_bottom_backdrop.bin`, written by its
  `scripts/gen_menu_art.py`) are Emerald 3DS's too, and so are the battle
  buttons' design and pictures (`3ds_port/src/3ds_bottom_battle*`, the two
  `.bin` files cut from the output of its `scripts/gen_battle_art.py`).

## Libraries used by the build

- **libctru, citro2d, citro3d** (devkitPro), zlib licence.
- **devkitARM / GCC / newlib** — toolchain and C library.

## Game content

Pokémon FireRed and LeafGreen's code, data, graphics, audio and text are
© Nintendo, Game Freak and Creatures. None of it is included in this
repository.
