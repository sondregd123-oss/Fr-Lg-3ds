#ifndef GUARD_3DS_PPU_H
#define GUARD_3DS_PPU_H

/*
 * A software GBA picture processor: tiled video modes 0-2, one line at a time.
 *
 * Plain C over four blocks of memory, with no game or SDK header, so the same
 * file builds for the console and for tests on a PC (tests/ppu_test.c).
 */

#include <stdint.h>

#define PPU_WIDTH  240
#define PPU_HEIGHT 160

struct PpuMemory
{
    const uint8_t *vram;      /* 96 KiB, 4-byte aligned */
    const uint16_t *palette;  /* 512 colours: backgrounds, then sprites */
    const uint16_t *oam;      /* 128 sprites of four halfwords */
    const volatile uint16_t *io; /* the registers from 0x04000000 on */
};

/* Call before line 0: lists the frame's sprites and reloads the affine
 * backgrounds' reference points. */
void Ppu_BeginFrame(const struct PpuMemory *mem);
/* Draws one line as 15-bit colours (red in the low bits) with the registers as
 * they are now. Lines go in order, 0 to 159. */
void Ppu_DrawLine(const struct PpuMemory *mem, int line, uint16_t *out);

#endif
