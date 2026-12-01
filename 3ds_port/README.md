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
| `Makefile` | `make`: the `.3dsx`; `make objs`: everything the link takes; `make data`: the data alone |
| `include/3ds_platform.h` | the boundary between native and bridge units |
| `compat/port_platform.h` | the bridge API game units call |
| `compat/port_audio_protocol.h` | how m4a.c describes song commands to the backend |
| `compat/port_log.h` | `PORT_LOG` for game units |
| `src/main_3ds.c` | native: entry point, console, RomFS, frame pacing, buttons |
| `src/3ds_game_bridge.c` | bridge: the emulated GBA's registers and BIOS gaps, the frame boundary (`VBlankIntrWait`), flash, entry into `AgbMain` |
| `src/3ds_script_loader.c` | bridge: fills the script and song regions from RomFS at start-up |
| `scripts/ctr_bundle.py` | the bundling mechanism (see below) |
| `scripts/gen_script_bundle.py`, `scripts/gen_sound_bundle.py` | its script and song halves |

## The frame

`AgbMain` keeps its own loop. Every `VBlankIntrWait` is the frame boundary:
the bridge runs the game's VBlank handler as the GBA would, then the native
side waits for the console's VBlank, presents, and reads the buttons into
`REG_KEYINPUT`.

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

## Status (milestones 2-4)

The game runs its own loop and draws on the top screen: each frame the software
renderer (`src/platform/gba_fast_draw.c`, from patch 0002, with 256-colour
text backgrounds added by patch 0004) draws the 240x160 picture line by line,
running the H-blank and V-count interrupts and H-blank DMA, and the native side
shows it scaled 1.5x (nearest pixel) and centred. The copyright screen, the
intro, the title screen and the new-game speech show correctly, and the buttons
reach the game. The bottom screen is a log console with a frame counter and the
main GBA video registers (a debug aid). Not yet: audio (queued frames are
dropped), saving to SD (saves stay in RAM) and soft reset (it exits).
