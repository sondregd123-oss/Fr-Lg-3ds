/*
 * Native entry point and platform services (libctru).
 *
 * The top screen shows the GBA picture, scaled 1.5x (nearest pixel) to
 * 360x240 and centred, written straight into the framebuffer. The bottom
 * screen is a text console for the log and a frame counter. Frames are paced
 * by the console's VBlank, and the buttons are read for the game.
 *
 * Structure after Emerald 3DS's 3ds_port/src/main_3ds.c and 3ds_platform.c
 * (Zallax and contributors, https://github.com/ZallaxDev/emerald-3ds,
 * CC BY-NC-SA 4.0), much reduced: no Citro3D compositor, audio, heap
 * override, HOME Menu forwarder or settings yet.
 */

#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "3ds_platform.h"

/* PORT_LOG (compat/port_log.h) from game units lands on the console. */
unsigned char g_PortLogActive = 1;

static bool sRomfs;
static uint32_t sFrames;

/* ── Top screen ───────────────────────────────────────────────────────────── */
#define TOP_WIDTH  400
#define TOP_HEIGHT 240
/* The GBA picture scaled 1.5x: 360x240, with 20-pixel black margins. */
#define VIEW_WIDTH  (CTR_GBA_WIDTH * 3 / 2)
#define VIEW_HEIGHT (CTR_GBA_HEIGHT * 3 / 2)
#define VIEW_LEFT   ((TOP_WIDTH - VIEW_WIDTH) / 2)

/* GBA BGR555 to the framebuffer's RGB565, for every 15-bit colour. */
static u16 sColor565[0x8000];
/* Which GBA column and row each screen column and row shows. */
static u16 sSourceX[VIEW_WIDTH];
static u16 sSourceY[VIEW_HEIGHT];

static void InitTopScreen(void)
{
    for (u32 c = 0; c < 0x8000; c++)
    {
        u32 r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
        /* 5-bit green widened to 6 bits by repeating its top bit. */
        sColor565[c] = (u16)((r << 11) | (((g << 1) | (g >> 4)) << 5) | b);
    }
    for (u32 x = 0; x < VIEW_WIDTH; x++)
        sSourceX[x] = (u16)(x * 2 / 3);
    for (u32 y = 0; y < VIEW_HEIGHT; y++)
        sSourceY[y] = (u16)(y * 2 / 3);
    gfxSetScreenFormat(GFX_TOP, GSP_RGB565_OES);
    gfxSetDoubleBuffering(GFX_TOP, true);
}

void CtrPlatform_DrawGbaFrame(const uint16_t *pixels)
{
    u16 width, height;
    /* The framebuffer is the screen turned 90 degrees: 240 pixels per column,
     * columns left to right, each column from the bottom of the screen up. */
    u16 *fb = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &width, &height);

    if (fb == NULL || width != TOP_HEIGHT || height != TOP_WIDTH)
        return;
    for (u32 x = 0; x < TOP_WIDTH; x++)
    {
        u16 *column = fb + x * TOP_HEIGHT;

        if (x < VIEW_LEFT || x >= VIEW_LEFT + VIEW_WIDTH)
        {
            memset(column, 0, TOP_HEIGHT * sizeof(u16));
            continue;
        }
        const uint16_t *source = pixels + sSourceX[x - VIEW_LEFT];
        for (u32 y = 0; y < VIEW_HEIGHT; y++)
            column[TOP_HEIGHT - 1 - y] = sColor565[source[sSourceY[y] * CTR_GBA_WIDTH] & 0x7FFF];
    }
}

void Port_Log_Printf(const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}

void CtrPlatform_Log(const char *message)
{
    printf("%s\n", message);
}

bool CtrPlatform_Init(void)
{
    Result rc;

    gfxInitDefault();
    InitTopScreen();
    consoleInit(GFX_BOTTOM, NULL);
    printf("FireRed 3DS (milestone 2)\n\n");

    rc = romfsInit();
    sRomfs = R_SUCCEEDED(rc);
    if (!sRomfs)
        printf("romfsInit failed: %08lX\n", (unsigned long)rc);
    return sRomfs;
}

bool CtrPlatform_BeginFrame(void)
{
    if (!aptMainLoop())
        return false;
    hidScanInput();
    return true;
}

void CtrPlatform_EndFrame(void)
{
    /* Row 20 of the console: a live count shows the game loop is running. */
    if (sFrames % 30 == 0)
        printf("\x1b[20;0Hframe %lu  \n", (unsigned long)sFrames);
    sFrames++;
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

uint16_t CtrPlatform_GbaKeys(void)
{
    /* KEY_UP and friends cover both the D-pad and the Circle Pad. */
    static const struct { u32 ctr; uint16_t gba; } map[] = {
        { KEY_A, 1 << 0 }, { KEY_B, 1 << 1 }, { KEY_SELECT, 1 << 2 }, { KEY_START, 1 << 3 },
        { KEY_RIGHT, 1 << 4 }, { KEY_LEFT, 1 << 5 }, { KEY_UP, 1 << 6 }, { KEY_DOWN, 1 << 7 },
        { KEY_R, 1 << 8 }, { KEY_L, 1 << 9 },
    };
    u32 held = hidKeysHeld();
    uint16_t keys = 0;

    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (held & map[i].ctr)
            keys |= map[i].gba;
    return keys;
}

void CtrPlatform_Shutdown(void)
{
    if (sRomfs)
        romfsExit();
    gfxExit();
}

void CtrPlatform_Fatal(const char *message)
{
    printf("\n\x1b[31mFATAL:\x1b[0m %s\n\nPress START to exit.\n", message);
    while (aptMainLoop())
    {
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
    CtrPlatform_Shutdown();
    exit(1);
}

int main(void)
{
    if (!CtrPlatform_Init())
        CtrPlatform_Fatal("RomFS could not be mounted");
    if (!CtrPlatform_BeginFrame())
    {
        CtrPlatform_Shutdown();
        return 0;
    }
    /* The game owns the loop from here: it returns only through exit(). */
    CtrGame_Init();
    CtrPlatform_Shutdown();
    return 0;
}
