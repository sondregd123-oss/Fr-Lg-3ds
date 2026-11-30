/*
 * Native entry point and platform services (libctru).
 *
 * Milestone 1: enough to run the game's own loop on the console. The bottom
 * screen is a text console for the log and a frame counter; the top screen is
 * not drawn yet (the GBA picture comes with the video backend). Frames are
 * paced by the console's VBlank, and the buttons are read for the game.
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

#include "3ds_platform.h"

/* PORT_LOG (compat/port_log.h) from game units lands on the console. */
unsigned char g_PortLogActive = 1;

static bool sRomfs;
static uint32_t sFrames;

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
    consoleInit(GFX_BOTTOM, NULL);
    printf("FireRed 3DS (milestone 1)\n\n");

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
