# 3ds_port

The Nintendo 3DS backend. It is built inside a bootstrapped tree
(`python tools/bootstrap.py --make`), where it lives at `3ds_port/` next to the
decompilation it compiles; `make` there builds `pokefirered_3ds.3dsx`.

It follows Emerald 3DS's split: game translation units (the decompilation plus
bridge files, built with `-DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE -DMODERN=1`,
seeing only `compat/` and `include/`) and native translation units (libctru),
joined by the plain C calls in `include/3ds_platform.h`.

| Path | What |
|---|---|
| `Makefile` | `make`: the `.3dsx`; `make objs`: everything the link takes; `make data`: the data alone; `make verify`: the tests that run on the PC |
| `include/3ds_platform.h` | the boundary between native and bridge units |
| `compat/port_platform.h` | the bridge API game units call |
| `compat/port_audio_protocol.h` | how m4a.c describes song commands to the backend |
| `compat/port_log.h` | `PORT_LOG` for game units |
| `compat/port_touch.h` | where the game takes up what was tapped on the bottom screen |
| `compat/port_wide.h` | where the game tells the wide field view what it draws |
| `compat/port_extras.h` | the optional settings, as the game asks for them |
| `src/main_3ds.c` | native: entry point, console, RomFS, the top screen, frame pacing, buttons |
| `src/3ds_fault.c`, `include/3ds_fault.h` | native: lets a null access do nothing, as on the GBA (see below) |
| `src/3ds_audio.c` | native: the mixer's frames to NDSP |
| `src/3ds_game_bridge.c` | bridge: the emulated GBA's registers and BIOS gaps, the frame boundary (`VBlankIntrWait`), soft reset, entry into `AgbMain` |
| `src/3ds_ppu.c`, `include/3ds_ppu.h` | the GBA picture, line by line, in software |
| `src/3ds_wide.c`, `include/3ds_wide.h` | bridge: the world on the whole top screen (see below) |
| `src/3ds_extras.c`, `include/3ds_extras.h` | bridge: the optional settings, the clock, the light of day and night |
| `src/3ds_bottom.c`, `include/3ds_bottom.h` | bridge: the touch menu on the bottom screen (see below) |
| `src/3ds_bottom_plate.inc`, `src/3ds_bottom_art.h`, `src/3ds_bottom_backdrop.bin` | its buttons, icons and backdrop, from Emerald 3DS |
| `src/3ds_bottom_battle.inc`, `src/3ds_bottom_battle_art.bin`, `src/3ds_bottom_battle_backdrop.bin` | the battle's buttons, their pictures and their backdrop, from Emerald 3DS |
| `src/3ds_save.c` | bridge: the cartridge's flash as a file on the SD card |
| `src/3ds_script_loader.c` | bridge: fills the script and song regions from RomFS at start-up |
| `src/3ds_test.c` | bridge: scripted test runs (see below) |
| `src/game_begin.s`, `src/game_end.s` | mark where the game's variables begin and end, for soft reset |
| `tests/ppu_test.c` | checks the renderer against a plain, slow one (`make verify`) |
| `tests/fault_test.c` | checks the fault handler's instruction decoder (`make verify`) |
| `scripts/ctr_bundle.py` | the bundling mechanism (see below) |
| `scripts/gen_script_bundle.py`, `scripts/gen_sound_bundle.py` | its script and song halves |

## The frame

`AgbMain` keeps its own loop. Every `VBlankIntrWait` is the frame boundary:
the bridge draws the 160 lines, running the H-blank and V-count interrupts and
the H-blank DMA between them, then runs the game's VBlank handler as the GBA
would. The native side puts the picture on the top screen at one and a half
times its size, 360x240 with its edges carried on to the sides, waits for the
console's VBlank and reads the buttons into `REG_KEYINPUT`. A battle is drawn 268
pixels wide, so that its picture goes on there. When the console is too slow for 60 pictures a
second, pictures are skipped (three in a row at most) and the game keeps its
speed.

## The wide field

In the world there is no GBA picture: `src/3ds_wide.c` draws 400x240 pixels of it
at their own size, the GBA's 240x160 in the middle. The ground is a picture of the
maps around the player, neighbours included, kept up to date as the game draws its
own (`patches/pokefirered/0008-wide-view.patch`). Sprites come from their whole
coordinates, and the game's text windows move to the bottom or the corner they
belong to. People appear as far as the screen goes; the game has room for sixteen,
and those the GBA would show come first. Battle transitions cover the whole screen.
Beyond the walls of a small room there is nothing, so that stays black.

## Struct layout

The GBA's compilers round every struct up to four bytes (`-mabi=apcs-gnu`), the
3DS's do not. The game depends on it, and the save file is made of its structs,
so game units are built with `-mstructure-size-boundary=32`. Every struct of the
game then has the GBA's layout, and `3ds_game_bridge.c` checks the save blocks'
sizes when it is compiled.

## Null accesses

On the GBA, address 0 is the BIOS: reading it gives a useless number, writing it
does nothing, and the game does both in many places (typically a screen's V-blank
handler running once more after the screen freed its data). On the 3DS it is a
crash. The places found are guarded under `PORTABLE` in
`patches/pokefirered/0005-null-accesses-and-waits.patch`. For those not found,
`src/3ds_fault.c` catches the data abort, gives 0 to a load, drops a store and
goes on; the bottom screen says where it was, for `addr2line` on the `.elf`.

## The bottom screen

The map, the party, the bag, the trainer card, saving and the options, by touch,
in the layout of Emerald 3DS 0.5. The pages read the game's variables; a tap that
does something becomes a request that the game takes up where it handles START
(`patches/pokefirered/0006-touch-menu.patch`). A screen of the game's opened this
way is shown on the bottom screen while the top screen keeps the world, and the
console's buttons work it. START itself opens the game's own menu on the top
screen, as always. The shoe at the top right is running without holding B, Y is
the registered item, and OPTION > SYSTEM shows the log and the timings.

`src/3ds_bottom_backdrop.bin` is RGB565, column by column, each from the bottom
row up: what Emerald 3DS's `scripts/gen_menu_art.py` writes, without its header.

In a battle the bottom screen has the action, the moves with their type, PP, power
and accuracy, the target of a double battle, and YES and NO. The game's own menus
stay on the top screen: a tap puts their cursor on the choice and presses A or B
there (`patches/pokefirered/0007-battle-touch.patch`), so buttons and touch can be
mixed. In a wild battle a ball can be thrown without opening the bag.
`src/3ds_bottom_battle_backdrop.bin` and `src/3ds_bottom_battle_art.bin` are cut
from what Emerald 3DS's `scripts/gen_battle_art.py` writes.

## Optional settings

OPTION > EXTRAS and OPTION > CHEATS. All are off until changed, and then the game
is the GBA's. They are kept in `sdmc:/3ds/pokefirered/settings.txt`, apart from the
save, and what they change in the game is `patches/pokefirered/0009-optional-settings.patch`
and `0010-more-optional-settings.patch`.

- DAY / NIGHT: the light outdoors, by the console's clock (AUTO) or always the same.
  CLOCK SPEED makes AUTO's day shorter: at 60X it takes 24 minutes. Text, rooms,
  caves and battles keep their colours, and windows and lamps don't light up.
- SPEED: the game up to four times as fast, with its music at the usual speed.
- RUN INDOORS, HMS WITHOUT MOVE (the badge and the HM in the TM case do: Cut, Rock
  Smash, Strength, Surf, Waterfall; not Fly and Flash, which are used from the party
  screen), REPEL PROMPT, INFINITE TMS, EXP FOR CATCHING, PARTY EXP SHARE, TRADE EVO
  LV. 40 (while holding the item, if the trade takes one).
- VISIBLE WILD: wild Pokémon wander in the grass, in caves and on water as their
  party icons, and touching one starts the battle with it, instead of meeting them at
  random. Shiny ones sparkle. Without the SILPH SCOPE the tower's are question marks.
- IVS AND EVS: A on the summary's skills page shows the IVs, the EVs and the stats.
- PHYS/SPEC SPLIT: whether a move is physical or special goes by the move, as from
  Generation IV on, and the battle's buttons and the summary say which. The opponent's
  habits still go by the type (what it reckons as damage does not), and battles with
  another player don't use it.
- AREA WILD LIST: tapping the map's title lists the area's wild Pokémon with their
  levels and chances, those not seen yet as ???; tapping the list turns the page.
  REPEL STEPS: how many are left, in the title.
- Cheats: WILD ENCOUNTERS, SHINY ODDS, ALWAYS CATCH, INFINITE MONEY, FAST EGGS,
  INSTANT VICTORY (every opponent faints at once, so nothing can be caught; not in the
  Safari Zone and against ghosts), any item into the bag, healing the party, filling the
  Pokédex.

## Saving

`sdmc:/3ds/pokefirered/pokefirered.sav` is the cartridge's 128 KiB flash, the
format emulators use for a FireRed save. Each write changes only its own range of
the file, so the older of the game's two save slots survives a write cut short.

## Test runs

If `sdmc:/3ds/pokefirered/test/script.txt` exists, the buttons come from it and
the game writes pictures and timings beside it, with a save file of its own.
`src/3ds_test.c` describes the commands. Without the file it does nothing.

## Script and song data

Script bytecode and MP2K songs carry 32-bit pointers at unaligned offsets,
which 3dsxtool refuses to relocate. Those objects are assembled but not linked:
the executable reserves a zeroed region of the same size with every label at
its real offset (`build/3ds_script_blob.s`, `build/3ds_song_blob.s`, generated
with `--blob` before the link), and after the link `--bundle` writes the
payload and its relocations to `romfs/`, which `src/3ds_script_loader.c`
applies at start-up. Bundled: the six script files, Mystery Event's script data
(`data/mystery_event_msg.s`, its `.rodata` renamed to `script_data`) and all
347 songs.

## Status

The game runs from the intro through a new game: it has the GBA's picture,
buttons, saving and loading, and soft reset (A+B+START+SELECT). Sound is sent to
NDSP, which needs the console's DSP firmware (`sdmc:/3ds/dspfirm.cdc`, dumped
with the DSP1 homebrew); without it the game is silent. Not there: the link
cable and the wireless adapter.
