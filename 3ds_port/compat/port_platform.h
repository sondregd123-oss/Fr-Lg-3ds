#ifndef GUARD_PORT_PLATFORM_H
#define GUARD_PORT_PLATFORM_H

/*
 * The bridge as seen by game translation units.
 *
 * Game translation units (the decompilation plus the port's bridge files) are
 * compiled with -DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE -DMODERN=1 and see
 * this header; the ARM11 backend in 3ds_port/src implements it. Native
 * translation units never include it, and it never includes an SDK header.
 *
 * Adapted from Emerald 3DS's 3ds_port/compat/port_platform.h (Zallax and
 * contributors, https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
 * Changes: cut down to what FireRed's patched files use. Game data is linked
 * into the executable for now, so of Emerald's data-pack API only the asset
 * calls src/platform/bios.c makes are kept; the map, script, font, locale
 * and debug-channel calls are left out.
 */

#include <stdbool.h>
#include "global.h"

/* ── Platform lifecycle hooks called from the shared main loop ───────────── */
void Port_InitVramBanks(void);
void Port_SyncVramToHardware(void);
void Port_AudioSyncPlayerState(void);
void Port_RecordMainLoopIteration(void);

/* ── Assets ───────────────────────────────────────────────────────────────
 * Used by the decompressors in src/platform/bios.c. With the data linked in,
 * a pointer is already the data: the backend resolves every pointer to
 * itself and loads nothing.
 */
const char *Port_GetAssetPath(const void *ptr);
bool Port_LoadAssetPointerToBuffer(const void *ptr, void *dest, u32 maxSize);
bool Port_LoadAssetPointerToBufferSized(const void *ptr, void *dest, u32 size);
const void *Port_ResolveAssetPointer(const void *ptr);

/* ── Save storage ────────────────────────────────────────────────────────── */
void Port_SaveInit(void);
bool Port_SaveIsAvailable(void);
u16 Port_WriteFlash(u32 offset, const void *data, u32 size);

/* ── Audio debug channel (the mixer marks its own frame with it) ────────── */
void Port_SetAudioDebugEx(u16 tag, u16 a, u16 b, u16 c, u16 d);

#endif
