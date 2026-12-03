/*
 * Native entry point and platform services (libctru).
 *
 * The top screen shows the world pixel for pixel (3ds_wide.c), and the game's
 * other screens one and a half times their size, written straight into the
 * framebuffer. The bottom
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
/* GBA BGR555 to the framebuffer's RGB565, for every 15-bit colour. */
static u16 sColor565[0x8000];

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

uint16_t *CtrPlatform_TopPicture(void)
{
    u16 width, height;
    u16 *fb = (u16 *)gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &width, &height);

    return width == CTR_TOP_HEIGHT && height == CTR_TOP_WIDTH ? fb : NULL;
}

/* Halfway between two colours. */
static u16 Middle(u16 a, u16 b)
{
    return (a & b) + (((a ^ b) & 0xF7DE) >> 1);
}

/* A column of the GBA's picture as one of the screen's: of each two pixels, one,
 * the middle and the other. */
static void ScaleColumn(const uint16_t *source, int rowLength, u16 *out)
{
    out += CTR_TOP_HEIGHT;
    for (u32 y = 0; y < CTR_GBA_HEIGHT; y += 2, source += rowLength * 2)
    {
        u16 a = sColor565[source[0] & 0x7FFF], b = sColor565[source[rowLength] & 0x7FFF];

        *--out = a;
        *--out = Middle(a, b);
        *--out = b;
    }
}

/* One and a half times its size the GBA's picture is as high as the screen and
 * leaves 20 pixels on each side. They show the margins, or if there are none, the
 * outermost columns go on. */
void CtrPlatform_DrawGbaFrame(const uint16_t *pixels, int margin)
{
    u16 *fb = CtrPlatform_TopPicture();
    int rowLength = CTR_GBA_WIDTH + 2 * margin;
    int left = (CTR_TOP_WIDTH - rowLength * 3 / 2) / 2, right = left + rowLength * 3 / 2;

    if (fb == NULL)
        return;
    for (int x = 0; x < rowLength; x += 2)
    {
        u16 columns[3][CTR_TOP_HEIGHT];

        ScaleColumn(pixels + x, rowLength, columns[0]);
        ScaleColumn(pixels + x + 1, rowLength, columns[2]);
        for (u32 y = 0; y < CTR_TOP_HEIGHT; y++)
            columns[1][y] = Middle(columns[0][y], columns[2][y]);
        for (int i = 0; i < 3; i++)
        {
            int at = left + x / 2 * 3 + i;

            if (at >= 0 && at < CTR_TOP_WIDTH)
                memcpy(fb + at * CTR_TOP_HEIGHT, columns[i], sizeof(columns[i]));
        }
    }
    for (int x = 0; x < left; x++)
    {
        memcpy(fb + x * CTR_TOP_HEIGHT, fb + left * CTR_TOP_HEIGHT, CTR_TOP_HEIGHT * sizeof(*fb));
        memcpy(fb + (right + x) * CTR_TOP_HEIGHT, fb + (right - 1) * CTR_TOP_HEIGHT, CTR_TOP_HEIGHT * sizeof(*fb));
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

int64_t CtrPlatform_Seconds(void)
{
    return time(NULL);
}

/* ── Small files ──────────────────────────────────────────────────────────── */
/* A thread writes them, waiting for the card while the game runs. */
static Thread sWriter;
static LightLock sWriterLock;
static char sWriterPath[80], sWriterText[1024];
static bool sWriterHasText, sWriterRuns;

static void WriteTexts(void *unused)
{
    static char path[sizeof(sWriterPath)], newPath[sizeof(sWriterPath) + 4], text[sizeof(sWriterText)];
    FILE *file;

    (void)unused;
    for (;;)
    {
        bool written;

        LightLock_Lock(&sWriterLock);
        if (!sWriterHasText)
        {
            sWriterRuns = false;
            LightLock_Unlock(&sWriterLock);
            return;
        }
        strcpy(path, sWriterPath);
        strcpy(text, sWriterText);
        sWriterHasText = false;
        LightLock_Unlock(&sWriterLock);

        /* Whole before it takes the old one's place. */
        snprintf(newPath, sizeof(newPath), "%s.new", path);
        file = fopen(newPath, "w");
        if (file == NULL)
            continue;
        written = fputs(text, file) >= 0;
        written = fclose(file) == 0 && written;
        if (written)
        {
            remove(path);
            rename(newPath, path);
        }
    }
}

static void WaitForWriter(void)
{
    if (sWriter == NULL)
        return;
    threadJoin(sWriter, U64_MAX);
    threadFree(sWriter);
    sWriter = NULL;
}

void CtrPlatform_WriteText(const char *path, const char *text)
{
    bool runs;

    LightLock_Lock(&sWriterLock);
    snprintf(sWriterPath, sizeof(sWriterPath), "%s", path);
    snprintf(sWriterText, sizeof(sWriterText), "%s", text);
    sWriterHasText = true;
    runs = sWriterRuns;
    sWriterRuns = true;
    LightLock_Unlock(&sWriterLock);
    if (runs)
        return;
    WaitForWriter();
    sWriter = threadCreate(WriteTexts, NULL, 16 * 1024, 0x31, -2, false);
    if (sWriter == NULL)
        WriteTexts(NULL);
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
    LightLock_Init(&sWriterLock);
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

/* At more than the GBA's speed only some steps are owed to a VBlank; what is left
 * over of one is kept, in halves. */
static int sSpeed = 2, sOver;

void CtrPlatform_SetSpeed(int halves)
{
    if (halves != sSpeed)
        sOver = 0;
    sSpeed = halves;
}

bool CtrPlatform_StepCounts(void)
{
    return sOver + 2 >= sSpeed;
}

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
    if (!CtrPlatform_StepCounts())
        return false;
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
    if (!CtrPlatform_StepCounts())
    {
        sOver += 2;
        return;
    }
    sOver += 2 - sSpeed;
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
    WaitForWriter();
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
