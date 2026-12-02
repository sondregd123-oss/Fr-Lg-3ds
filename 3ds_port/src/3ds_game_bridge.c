/*
 * The game side of the bridge: what the GBA hardware, BIOS, crt0 and linker
 * script provided, for the decompilation running on the ARM11.
 *
 * A bridge unit: built with the game's flags and headers, it reaches libctru
 * only through include/3ds_platform.h.
 *
 * Milestone 1 scope: the game links and its loop runs. Saves stay in RAM
 * (FLASH_BASE) and audio frames are dropped; writing the save to SD and
 * queueing audio to NDSP come with later milestones.
 *
 * The frame model, the emulated interrupt registers and the flash verify
 * functions follow Emerald 3DS's 3ds_port/src/3ds_game_bridge.c,
 * 3ds_game_full.c and 3ds_compat.c (Zallax and contributors,
 * https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "main.h"
#include "malloc.h"
#include "title_screen.h"
#include "berry_fix_program.h"
#include "gba/flash_internal.h"
#include "platform.h"
#include "port_platform.h"
#include "port_log.h"
#include "3ds_platform.h"

/* 3ds_script_loader.c */
bool CtrScripts_Init(void);
bool CtrSongs_Init(void);

/* ── Emulated interrupt registers (include/global.h redirects REG_IME etc.) ─ */
volatile unsigned short gPortEmuIME;
volatile unsigned short gPortEmuIE;
volatile unsigned short gPortEmuIF;
volatile unsigned short gPortEmuDISPSTAT;

/* ── What crt0.s, rom_header.s and the linker script defined on the GBA ───── */
/* InitIntrHandlers copies the interrupt dispatcher into IWRAM; here the
 * bridge calls the handlers itself, so the copy is never run. */
u32 intr_main[0x200];
/* The game's malloc arena (src/malloc.c). */
u8 gHeap[HEAP_SIZE] ALIGNED(4);
const char RomHeaderGameCode[GAME_CODE_LENGTH] = { 'B', 'P', 'R', 'E' };
const char RomHeaderSoftwareVersion = 0;

/* ── BIOS calls src/platform/bios.c does not provide ──────────────────────── */
s32 Div(s32 num, s32 denom)
{
    return denom != 0 ? num / denom : 0;
}

/* The BIOS reset of the emulated hardware. The registers come back as at
 * power-on, which is not all zero: the affine backgrounds' scale (BG2PA/PD,
 * BG3PA/PD) is 1.0. FireRed's Oak speech draws Oak on an affine BG2 before it
 * ever sets those, so with zeroes he is invisible. EWRAM and IWRAM are the
 * game's C variables here and are left alone; the serial and sound registers
 * are cleared with the rest. */
void RegisterRamReset(u32 resetFlags)
{
    if (resetFlags & RESET_PALETTE)
        memset(PLTT, 0, PLTT_SIZE);
    if (resetFlags & RESET_VRAM)
        memset(VRAM_, 0, VRAM_SIZE);
    if (resetFlags & RESET_OAM)
        memset(OAM, 0, OAM_SIZE);
    if (resetFlags & RESET_REGS)
    {
        u16 keys = REG_KEYINPUT;

        memset(REG_BASE, 0, 0x400);
        REG_KEYINPUT = keys;
        REG_BG2PA = 0x100;
        REG_BG2PD = 0x100;
        REG_BG3PA = 0x100;
        REG_BG3PD = 0x100;
    }
}

/* The GBA debug printer (src/isagbprn.c is not built). */
#ifdef AGBPrintInit
#undef AGBPrintInit
#endif
void AGBPrintInit(void)
{
}

void AGBAssert(const char *pFile, int nLine, const char *pExpression, int nStopProgram)
{
    PORT_LOG("assert %s:%d: %s\n", pFile, nLine, pExpression);
    if (nStopProgram)
        CtrPlatform_Fatal("game assertion failed");
}

/* The Berry Program Update is a GBA link program (src/berry_fix_program.c is
 * not built); its title-screen key combination goes back to the title. */
void CB2_InitBerryFixProgram(void)
{
    SetMainCallback2(CB2_InitTitleScreen);
}

/* ── Platform_* (include/platform.h) ──────────────────────────────────────── */
void Platform_StoreSaveFile(void)
{
}

void Platform_ReadFlash(u16 sectorNum, u32 offset, u8 *dest, u32 size)
{
    u32 address = ((u32)sectorNum << 12) + offset;

    if (address >= sizeof(FLASH_BASE) || size > sizeof(FLASH_BASE) - address)
    {
        PORT_LOG("flash read out of range: %lu+%lu\n", (unsigned long)address, (unsigned long)size);
        return;
    }
    memcpy(dest, FLASH_BASE + address, size);
}

/* m4aSoundVSync hands over one mixer frame per VBlank. Its count is in bytes:
 * two 32-bit values (left, right) per stereo sample. */
void Platform_QueueAudio(s32 *audioBuffer, s32 byteCount)
{
    CtrAudio_Queue((const int32_t *)audioBuffer, byteCount / (s32)(2 * sizeof(s32)));
}

u16 Platform_GetKeyInput(void)
{
    u16 held = CtrPlatform_GbaKeys();

    REG_KEYINPUT = held ^ KEYS_MASK;
    return held;
}

/* ── Port_* (compat/port_platform.h) ──────────────────────────────────────── */
/* The game data is linked in: every pointer already is its data. */
const char *Port_GetAssetPath(const void *ptr)
{
    (void)ptr;
    return NULL;
}

bool Port_LoadAssetPointerToBuffer(const void *ptr, void *dest, u32 maxSize)
{
    (void)ptr; (void)dest; (void)maxSize;
    return false;
}

bool Port_LoadAssetPointerToBufferSized(const void *ptr, void *dest, u32 size)
{
    (void)ptr; (void)dest; (void)size;
    return false;
}

const void *Port_ResolveAssetPointer(const void *ptr)
{
    return ptr;
}

/* Saves live in FLASH_BASE for now; milestone 6 writes them to SD. */
void Port_SaveInit(void)
{
}

bool Port_SaveIsAvailable(void)
{
    return false;
}

u16 Port_WriteFlash(u32 offset, const void *data, u32 size)
{
    if (offset >= sizeof(FLASH_BASE) || size > sizeof(FLASH_BASE) - offset)
        return 1;
    memcpy(FLASH_BASE + offset, data, size);
    return 0;
}

void Port_SetAudioDebugEx(u16 tag, u16 a, u16 b, u16 c, u16 d)
{
    (void)tag; (void)a; (void)b; (void)c; (void)d;
}

/* ── Flash verification (declared in gba/flash_internal.h for PORTABLE) ───── */
static u32 CompareSaveBytes(const u8 *src, const u8 *target, u32 n)
{
    while (n-- != 0)
    {
        if (*target++ != *src++)
            return (u32)(target - 1);
    }
    return 0;
}

u32 VerifyFlashSectorNBytes(u16 sectorNum, u8 *src, u32 n)
{
    u32 base;

    if (gFlash == NULL || sectorNum >= gFlash->sector.count || n == 0
     || n > gFlash->sector.size)
        return 1;
    base = (u32)sectorNum << gFlash->sector.shift;
    if (base >= sizeof(FLASH_BASE) || n > sizeof(FLASH_BASE) - base)
        return 1;
    return CompareSaveBytes(src, FLASH_BASE + base, n);
}

u32 VerifyFlashSector(u16 sectorNum, u8 *src)
{
    return VerifyFlashSectorNBytes(sectorNum, src, gFlash != NULL ? gFlash->sector.size : 0);
}

/* ── The frame ────────────────────────────────────────────────────────────── */
/* FireRed's interrupt table (gIntrTableTemplate in src/main.c) puts VBlank
 * fifth: V-count, serial, timer 3, H-blank, V-blank. */
#define FIRERED_INTR_VBLANK 4

/* The software renderer (src/platform/gba_fast_draw.c, from patch 0002). */
void DrawFrame(uint16_t *pixels);

static u16 sGbaFrame[CTR_GBA_WIDTH * CTR_GBA_HEIGHT];

/* AgbMain's loop ends every frame here. As on the GBA, the picture is drawn
 * line by line with the registers the last VBlank left (DrawFrame also runs
 * the H-blank and V-count interrupts and H-blank DMA for each line), then the
 * game's VBlank handler sets up the next frame; the console then presents the
 * picture and reads input. */
/* Debug aid: the GBA video registers on the bottom console, twice a second
 * (row 22 on; the frame counter is row 20). */
static void LogVideoRegisters(void)
{
    static u32 sCount;

    if (sCount++ % 30 != 0)
        return;
    printf("\x1b[22;0HDISP %04X BLD %04X ALPHA %04X Y %04X   \n"
           "BG0 %04X BG1 %04X BG2 %04X BG3 %04X  \n"
           "WIN IN %04X OUT %04X 0H %04X 0V %04X  \n"
           "BG2 PA %04X PB %04X PC %04X PD %04X  \n"
           "BG2 X %08lX Y %08lX   \n",
           REG_DISPCNT, REG_BLDCNT, REG_BLDALPHA, REG_BLDY,
           REG_BG0CNT, REG_BG1CNT, REG_BG2CNT, REG_BG3CNT,
           REG_WININ, REG_WINOUT, REG_WIN0H, REG_WIN0V,
           REG_BG2PA, REG_BG2PB, REG_BG2PC, REG_BG2PD,
           (unsigned long)REG_BG2X, (unsigned long)REG_BG2Y);
}

/* Debug aid: where each frame's time goes, averaged over 30 frames, on the
 * bottom console (rows 28-29). Stages: the game's own logic since the last
 * frame, the software renderer, the copy to the top screen, the game's VBlank
 * handler (which mixes the sound), and the wait for the console's VBlank. A
 * frame has 16.7 ms; logic + draw + copy + vblank above that halves the rate. */
enum { STAGE_LOGIC, STAGE_DRAW, STAGE_COPY, STAGE_VBLANK, STAGE_WAIT, STAGE_COUNT };
static u64 sStageTicks[STAGE_COUNT];
static u64 sFrameEnd;
static u64 sReportStart;
static u32 sReportFrames;

static void ReportFrameTimes(void)
{
    static const char *const names[STAGE_COUNT] = { "logic", "draw", "copy", "vblank", "wait" };
    u64 now = CtrPlatform_Ticks();
    float elapsedMs = CtrPlatform_TicksToMs(now - sReportStart);
    unsigned fps10 = elapsedMs > 0.0f ? (unsigned)(sReportFrames * 10000.0f / elapsedMs) : 0;

    printf("\x1b[28;0H%u.%u fps ms:", fps10 / 10, fps10 % 10);
    for (int i = 0; i < STAGE_COUNT; i++)
    {
        unsigned ms10 = (unsigned)(CtrPlatform_TicksToMs(sStageTicks[i]) * 10.0f / sReportFrames);

        printf(" %s %u.%u", names[i], ms10 / 10, ms10 % 10);
        sStageTicks[i] = 0;
    }
    printf("   \n");
    sReportFrames = 0;
    sReportStart = now;
}

void VBlankIntrWait(void)
{
    u64 t0 = CtrPlatform_Ticks(), t1, t2, t3, t4;

    if (sFrameEnd != 0)
        sStageTicks[STAGE_LOGIC] += t0 - sFrameEnd;
    LogVideoRegisters();
    DrawFrame(sGbaFrame);
    t1 = CtrPlatform_Ticks();
    CtrPlatform_DrawGbaFrame(sGbaFrame);
    t2 = CtrPlatform_Ticks();

    REG_VCOUNT = DISPLAY_HEIGHT;
    REG_DISPSTAT |= DISPSTAT_VBLANK;
    REG_IF |= INTR_FLAG_VBLANK;
    if (REG_IME && (REG_IE & INTR_FLAG_VBLANK) && gIntrTable[FIRERED_INTR_VBLANK] != NULL)
        gIntrTable[FIRERED_INTR_VBLANK]();
    REG_DISPSTAT &= ~DISPSTAT_VBLANK;
    REG_IF &= ~INTR_FLAG_VBLANK;
    REG_VCOUNT = 0;
    t3 = CtrPlatform_Ticks();

    CtrPlatform_EndFrame();
    t4 = CtrPlatform_Ticks();
    sStageTicks[STAGE_DRAW] += t1 - t0;
    sStageTicks[STAGE_COPY] += t2 - t1;
    sStageTicks[STAGE_VBLANK] += t3 - t2;
    sStageTicks[STAGE_WAIT] += t4 - t3;
    if (sReportStart == 0)
        sReportStart = t4;
    else if (++sReportFrames == 30)
        ReportFrameTimes();

    if (!CtrPlatform_BeginFrame())
    {
        CtrPlatform_Shutdown();
        exit(0);
    }
    REG_KEYINPUT = CtrPlatform_GbaKeys() ^ KEYS_MASK;
    sFrameEnd = CtrPlatform_Ticks();
}

/* The GBA soft reset (A+B+START+SELECT) restarts the game; restoring its
 * state comes later, so for now it ends the program. */
void SoftReset(u32 resetFlags)
{
    (void)resetFlags;
    CtrPlatform_Fatal("soft reset is not supported yet");
}

void CtrGame_Init(void)
{
    REG_KEYINPUT = KEYS_MASK;
    RegisterRamReset(RESET_ALL);
    REG_IME = 1;
    /* Erased flash reads as 0xFF: the game finds no save and starts new. */
    memset(FLASH_BASE, 0xFF, sizeof(FLASH_BASE));

    /* gScriptCmdTable and gSongTable point into these regions: without them
     * the game would run zeroes as scripts and songs. */
    if (!CtrScripts_Init())
        CtrPlatform_Fatal("script bundle missing (romfs:/scripts)");
    if (!CtrSongs_Init())
        CtrPlatform_Fatal("song bundle missing (romfs:/sound)");

    CtrPlatform_Log("entering AgbMain");
    AgbMain();
    CtrPlatform_Fatal("AgbMain returned");
}
