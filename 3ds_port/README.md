# 3ds_port

The Nintendo 3DS backend. It is built inside a bootstrapped tree
(`python tools/bootstrap.py --make`), where it lives at `3ds_port/` next to the
decompilation it compiles.

It follows Emerald 3DS's split: game translation units (the decompilation plus
bridge files, built with `-DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE -DMODERN=1`,
seeing only `compat/`) and native translation units (libctru, Citro2D/Citro3D,
NDSP), joined by plain C calls.

| Path | What |
|---|---|
| `Makefile` | `make objs`: game C units, bridge units and data for the ARM11; `make data`: the data alone |
| `compat/port_platform.h` | the bridge API game units call |
| `compat/port_audio_protocol.h` | how m4a.c describes song commands to the backend |
| `compat/port_log.h` | `PORT_LOG` for game units |
| `src/3ds_script_loader.c` | fills the script and song regions from RomFS at start-up |
| `scripts/ctr_bundle.py` | the bundling mechanism (see below) |
| `scripts/gen_script_bundle.py`, `scripts/gen_sound_bundle.py` | its script and song halves |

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

Status: every game C source, the data and the songs build, and every reference
to a script or song label resolves to its reserved region. Not yet built: the
native backend (`src/main_3ds.c` and the rest), the link into a `.3dsx`, and
the `--bundle` step that needs the linked ELF.
