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
| `Makefile` | `make objs` compiles the game translation units for the ARM11 |
| `compat/port_platform.h` | the bridge API game units call |
| `compat/port_audio_protocol.h` | how m4a.c describes song commands to the backend |
| `compat/port_log.h` | `PORT_LOG` for game units |

Status: every game C source compiles. Not yet built: the data and sound
assembly, the native backend (`src/`), and the link into a `.3dsx`.
