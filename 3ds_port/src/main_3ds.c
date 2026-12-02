/*
 * Native entry point and platform services (libctru).
 *
 * The top screen shows the GBA picture at its own size, 240x160, centred with
 * a black border and written straight into the framebuffer. The bottom
 * screen shows the touch menu (3ds_bottom.c), or the text console with the log
 * and a frame counter. Frames are paced by the console's VBlank, and the
 * buttons and the touch screen are read for the game.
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
#include <time.h>

#include "3ds_fault.h"
#include "3ds_platform.h"
#include "3ds_test.h"

/* libctru gives the main thread 32 KiB. */
u32 __stacksize__ = 256 * 1024;

/* PORT_LOG (compat/port_log.h) from game units lands on the console. */
unsigned char g_PortLogActive = 1;

static bool sRomfs;

/* ── Top screen ───────────────────────────────────────────────────────────── */
#define TOP_WIDTH  400
#define TOP_HEIGHT 240
/* One GBA pixel is one screen pixel, so the picture has black margins of 80
 * pixels left and right and 40 above and below. */
#define VIEW_LEFT  ((TOP_WIDTH - CTR_GBA_WIDTH) / 2)
#define VIEW_TOP   ((TOP_HEIGHT - CTR_GBA_HEIGHT) / 2)

/* GBA BGR555 to the framebuffer's RGB565, for every 15-bit colour. */
static u16 sColor565[0x8000];
/* How many of the two top framebuffers have had their black margins drawn:
 * the picture never touches the margins, so each is cleared once. */
static u32 sMarginsCleared;

static void InitTopScreen(void)
{
    for (u32 c = 0; c < 0x8000; c++)
    {
        u32 r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
        /* 5-bit green widened to 6 bits by repeating its top bit. */
        sColor565[c] = (u16)((r << 11) | (((g << 1) | (g >> 4)) << 5) | b);
    }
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
    if (sMarginsCleared < 2)
    {
        memset(fb, 0, TOP_WIDTH * TOP_HEIGHT * sizeof(u16));
        sMarginsCleared++;
    }
    for (u32 sx = 0; sx < CTR_GBA_WIDTH; sx++)
    {
        /* Screen row 0 is the last entry of the column. */
        u16 *out = fb + (VIEW_LEFT + sx) * TOP_HEIGHT + TOP_HEIGHT - 1 - VIEW_TOP;
        const uint16_t *source = pixels + sx;

        for (u32 sy = 0; sy < CTR_GBA_HEIGHT; sy++)
        {
            *out-- = sColor565[*source & 0x7FFF];
            source += CTR_GBA_WIDTH;
        }
    }
}

/* ── Bottom screen ────────────────────────────────────────────────────────── */
/* The console writes here and not on the screen, so that the log is kept while
 * the touch menu is shown. */
static u16 sLogPicture[CTR_BOTTOM_WIDTH * CTR_BOTTOM_HEIGHT];

static void InitBottomScreen(void)
{
    consoleInit(GFX_BOTTOM, NULL)->frameBuffer = sLogPicture;
}

void CtrPlatform_ShowBottom(const uint16_t *canvas, int left, int width)
{
    u16 rows, columns;
    u16 *fb = (u16 *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &rows, &columns);
    size_t start = left * CTR_BOTTOM_HEIGHT, size = width * CTR_BOTTOM_HEIGHT * sizeof(u16);

    if (fb == NULL || rows != CTR_BOTTOM_HEIGHT || columns != CTR_BOTTOM_WIDTH)
        return;
    memcpy(fb + start, (canvas != NULL ? canvas : sLogPicture) + start, size);
    GSPGPU_FlushDataCache(fb + start, size);
}

int CtrPlatform_MinuteOfDay(void)
{
    return (int)(time(NULL) / 60 % (24 * 60));
}

bool CtrPlatform_Touch(int *x, int *y)
{
    touchPosition at;

    if (!(hidKeysHeld() & KEY_TOUCH))
        return false;
    hidTouchRead(&at);
    *x = at.px;
    *y = at.py;
    return true;
}

void Port_Log_Printf(const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
}

uint64_t CtrPlatform_Ticks(void)
{
    return svcGetSystemTick();
}

float CtrPlatform_TicksToMs(uint64_t ticks)
{
    return (float)((double)ticks * 1000.0 / SYSCLOCK_ARM11);
}

void CtrPlatform_Log(const char *message)
{
    printf("%s\n", message);
}

static void OnVBlank(void *unused);

bool CtrPlatform_Init(void)
{
    Result rc;

    /* A New 3DS runs homebrew at the Old 3DS's 268 MHz without its L2 cache
     * unless asked; this asks for 804 MHz and the cache (no effect on an Old
     * 3DS). As Emerald 3DS does. */
    osSetSpeedupEnable(true);
    gfxInitDefault();
    InitTopScreen();
    InitBottomScreen();
    printf("FireRed 3DS\n\n");
    gspSetEventCallback(GSPGPU_EVENT_VBlank0, OnVBlank, NULL, false);

    rc = romfsInit();
    sRomfs = R_SUCCEEDED(rc);
    if (!sRomfs)
        printf("romfsInit failed: %08lX\n", (unsigned long)rc);
    /* Without NDSP the game still runs, silent. */
    CtrAudio_Init();
    CtrPlatform_ShowBottom(NULL, 0, CTR_BOTTOM_WIDTH);
    return sRomfs;
}

bool CtrPlatform_BeginFrame(void)
{
    if (!aptMainLoop())
        return false;
    hidScanInput();
    return true;
}

/* Pacing. The console's VBlanks are counted as they happen; each game step is
 * owed to one of them. */
#define MAX_SKIPPED 3   /* in a row: at least 15 pictures a second */
#define MAX_BEHIND  6   /* further than this, the lost time is let go */

static volatile u32 sVBlanks;
static const u32 *sMainStack;
static u32 sStepsDone;
static u32 sSkipped;

static void OnVBlank(void *unused)
{
    (void)unused;
    sVBlanks++;
    /* Five seconds without a game step: a test run writes down where. */
    if (sVBlanks - sStepsDone == 300)
        Test_LogStack(sMainStack - 0x1000, sMainStack);
}

bool CtrPlatform_ShouldDraw(void)
{
    if ((s32)(sVBlanks - sStepsDone) > 0 && sSkipped < MAX_SKIPPED)
    {
        sSkipped++;
        return false;
    }
    sSkipped = 0;
    return true;
}

/* Says once where each new kind of skipped access was (3ds_fault.c): the address
 * is for addr2line with the .elf. */
static void ReportFaults(void)
{
    static u32 reported, lastPc;
    u32 pc, count = Fault_Count(&pc);

    if (count != reported && pc != lastPc)
        printf("null access at %08lx\n", (unsigned long)pc);
    if (count != reported)
        lastPc = pc;
    reported = count;
}

void CtrPlatform_EndFrame(bool drawn)
{
    if (drawn)
    {
        gfxFlushBuffers();
        gfxSwapBuffers();
    }
    ReportFaults();
    sStepsDone++;
    while ((s32)(sVBlanks - sStepsDone) < 0)
        gspWaitForVBlank();
    if ((s32)(sVBlanks - sStepsDone) > MAX_BEHIND)
        sStepsDone = sVBlanks;
}

uint16_t CtrPlatform_GbaKeys(void)
{
    /* KEY_UP and friends cover both the D-pad and the Circle Pad. */
    static const struct { u32 ctr; uint16_t gba; } map[] = {
        { KEY_A, 1 << 0 }, { KEY_B, 1 << 1 }, { KEY_SELECT, 1 << 2 }, { KEY_START, 1 << 3 },
        { KEY_RIGHT, 1 << 4 }, { KEY_LEFT, 1 << 5 }, { KEY_UP, 1 << 6 }, { KEY_DOWN, 1 << 7 },
        { KEY_R, 1 << 8 }, { KEY_L, 1 << 9 }, { KEY_Y, 1 << 2 },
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
    gspSetEventCallback(GSPGPU_EVENT_VBlank0, NULL, NULL, false);
    CtrAudio_Shutdown();
    if (sRomfs)
        romfsExit();
    gfxExit();
}

void CtrPlatform_Fatal(const char *message)
{
    printf("\n\x1b[31mFATAL:\x1b[0m %s\n\nPress START to exit.\n", message);
    CtrPlatform_ShowBottom(NULL, 0, CTR_BOTTOM_WIDTH);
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
    sMainStack = __builtin_frame_address(0);
    Fault_Init();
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
