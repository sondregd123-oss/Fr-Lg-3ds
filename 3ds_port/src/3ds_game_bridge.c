/*
 * The game side of the bridge: what the GBA hardware, BIOS, crt0 and linker
 * script provided, for the decompilation running on the ARM11.
 *
 * A bridge unit: built with the game's flags and headers, it reaches libctru
 * only through include/3ds_platform.h.
 *
 * The frame model, the emulated interrupt registers and the flash verify
 * functions follow Emerald 3DS's 3ds_port/src/3ds_game_bridge.c,
 * 3ds_game_full.c and 3ds_compat.c (Zallax and contributors,
 * https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
 */

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "battle_main.h"
#include "main.h"
#include "malloc.h"
#include "title_screen.h"
#include "berry_fix_program.h"
#include "cgb_audio.h"
#include "gba/flash_internal.h"
#include "platform.h"
#include "platform/dma.h"
#include "port_platform.h"
#include "port_log.h"
#include "3ds_bottom.h"
#include "3ds_extras.h"
#include "3ds_platform.h"
#include "3ds_ppu.h"
#include "3ds_test.h"
#include "3ds_wide.h"

/* The game's malloc.h renames these to its own heap, which AgbMain sets up. */
#undef malloc
#undef calloc
#undef free

/* The GBA's struct sizes (-mstructure-size-boundary in the Makefile): without
 * them the save file is another format and some animations read wrongly. */
STATIC_ASSERT(sizeof(struct SaveBlock1) == 0x3D68, GbaSaveBlock1Size);
STATIC_ASSERT(sizeof(struct SaveBlock2) == 0xF24, GbaSaveBlock2Size);
STATIC_ASSERT(sizeof(union AffineAnimCmd) == 8, GbaAffineAnimCmdSize);

/* 3ds_script_loader.c */
bool CtrScripts_Init(void);
bool CtrSongs_Init(void);
/* 3ds_save.c */
bool Save_Flush(void);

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

/* What the compiler's division helpers return for a division by zero. The GBA
 * game's helpers give 0, and the game relies on it (the odds of a Master Ball);
 * the default here is the largest number. */
int __aeabi_idiv0(int value)
{
    (void)value;
    return 0;
}

long long __aeabi_ldiv0(long long value)
{
    (void)value;
    return 0;
}

/* The BIOS reset of the emulated hardware. The registers come back as at
 * power-on, which is not all zero: the affine backgrounds' scale (BG2PA/PD,
 * BG3PA/PD) is 1.0. FireRed's Oak speech draws Oak on an affine BG2 before it
 * ever sets those, so with zeroes he is invisible. EWRAM and IWRAM are the
 * game's C variables here and are left alone; the serial and sound registers
 * are cleared with the rest.
 *
 * The BIOS always leaves the display in forced blank, and the sound needs
 * that: only then does SetGpuReg write DISPSTAT at once when AgbMain turns on
 * the line 150 interrupt. Otherwise the write waits for V-blank, and the next
 * change to DISPSTAT replaces it: the game never hands over any sound. */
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
    REG_DISPCNT = DISPCNT_FORCED_BLANK;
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
/* FireRed's interrupt table (gIntrTableTemplate in src/main.c): V-count,
 * serial, timer 3, H-blank, V-blank. */
enum { FIRERED_INTR_VCOUNT = 0, FIRERED_INTR_HBLANK = 3, FIRERED_INTR_VBLANK = 4 };

static u16 sGbaFrame[PPU_MAX_WIDTH * CTR_GBA_HEIGHT];

/*
 * The 160 visible lines. For each, as on the GBA: the V-count interrupt (the
 * game hands its mixed sound over on line 150), the picture with the registers
 * as they are on that line, then H-blank DMA and the H-blank interrupt, which
 * change registers for the next line. A frame that is not drawn still runs
 * them: the game depends on the interrupts, not on the picture.
 */
static void RunVisibleLines(bool draw, bool wide, int margin)
{
    const struct PpuMemory mem = {
        VRAM_, (const uint16_t *)PLTT, (const uint16_t *)OAM, (const volatile uint16_t *)REG_BASE
    };

    Ppu_SetMargin(margin);
    if (draw)
        Ppu_BeginFrame(&mem);
    for (int line = 0; line < CTR_GBA_HEIGHT; line++)
    {
        REG_VCOUNT = line;
        if ((REG_DISPSTAT >> 8) == line)
        {
            REG_DISPSTAT |= DISPSTAT_VCOUNT;
            if (REG_DISPSTAT & DISPSTAT_VCOUNT_INTR)
                gIntrTable[FIRERED_INTR_VCOUNT]();
        }
        if (draw)
            Ppu_DrawLine(&mem, line, sGbaFrame + line * (CTR_GBA_WIDTH + 2 * margin));
        if (wide)
            Wide_TakeLine(line);
        REG_DISPSTAT |= DISPSTAT_HBLANK;
        RunDMAs(DMA_HBLANK);
        if (REG_DISPSTAT & DISPSTAT_HBLANK_INTR)
            gIntrTable[FIRERED_INTR_HBLANK]();
        REG_DISPSTAT &= ~(DISPSTAT_HBLANK | DISPSTAT_VCOUNT);
    }
}

/* Debug aid: where the time goes, averaged over a second, on the last rows of
 * the log (LOG on the touch menu). Per game step: its logic, the V-blank
 * handler (which mixes the sound), the line interrupts and the touch menu; per
 * drawn frame: the picture and its copy to the top screen. */
enum { TIME_LOGIC, TIME_VBLANK, TIME_LINES, TIME_MENU, TIME_PICTURE, TIME_COPY, TIME_COUNT };
static u64 sTimes[TIME_COUNT];
static u64 sStepEnd, sReportStart;
static u32 sSteps, sDrawn;

static unsigned Tenths(u64 ticks, u32 count)
{
    return count != 0 ? (unsigned)(CtrPlatform_TicksToMs(ticks) * 10.0f / count) : 0;
}

static void ReportTimes(u64 now)
{
    float seconds = CtrPlatform_TicksToMs(now - sReportStart) / 1000.0f;
    unsigned logic = Tenths(sTimes[TIME_LOGIC], sSteps), vblank = Tenths(sTimes[TIME_VBLANK], sSteps);
    unsigned lines = Tenths(sTimes[TIME_LINES], sSteps), menu = Tenths(sTimes[TIME_MENU], sSteps);
    unsigned picture = Tenths(sTimes[TIME_PICTURE], sDrawn), copy = Tenths(sTimes[TIME_COPY], sDrawn);

    printf("\x1b[27;0Hgame %u/s  drawn %u/s      \n"
           "ms: logic %u.%u vblank %u.%u lines %u.%u   \n"
           "    picture %u.%u copy %u.%u menu %u.%u  ",
           (unsigned)(sSteps / seconds + 0.5f), (unsigned)(sDrawn / seconds + 0.5f),
           logic / 10, logic % 10, vblank / 10, vblank % 10, lines / 10, lines % 10,
           picture / 10, picture % 10, copy / 10, copy % 10, menu / 10, menu % 10);
    Test_Log("game %u/s drawn %u/s; tenths of ms: logic %u vblank %u lines %u picture %u copy %u menu %u\n",
             (unsigned)(sSteps / seconds + 0.5f), (unsigned)(sDrawn / seconds + 0.5f),
             logic, vblank, lines, picture, copy, menu);
    memset(sTimes, 0, sizeof(sTimes));
    sSteps = sDrawn = 0;
    sReportStart = now;
}

static void QuitIfClosed(void)
{
    if (CtrPlatform_BeginFrame() && !Test_WantsToQuit())
        return;
    Save_Flush();
    Extras_Flush();
    CtrPlatform_Shutdown();
    exit(0);
}

/* AgbMain's loop ends every frame here: the lines are drawn with the registers
 * the last V-blank left, then the game's V-blank handler sets up the next
 * frame, and the console presents the picture and reads the buttons. */
void VBlankIntrWait(void)
{
    bool draw = CtrPlatform_ShouldDraw() || Test_NeedsPicture();
    bool held = Bottom_HoldsTop();
    /* The field has a picture of its own, the whole top screen's. */
    bool wide = draw && !held && Wide_Active() && CtrPlatform_TopPicture() != NULL;
    /* In a battle things come in from the sides: there is more of it there. */
    int margin = gMain.callback2 == BattleMainCB2 && !Bottom_WantsPicture() ? PPU_MARGIN : 0;
    u64 t0 = CtrPlatform_Ticks(), t1, t2, t3;

    if (sStepEnd != 0)
        sTimes[TIME_LOGIC] += t0 - sStepEnd;
    RunVisibleLines(draw && !wide, wide, margin);
    if (wide)
        Wide_Draw(CtrPlatform_TopPicture());
    t1 = CtrPlatform_Ticks();
    if (draw && Bottom_WantsPicture())
        Bottom_TakePicture(sGbaFrame);
    if (draw && !held && !wide)
        CtrPlatform_DrawGbaFrame(sGbaFrame, margin);
    t2 = CtrPlatform_Ticks();

    /* Timer 1 counts the GBA's clock from the intro on, and what it has reached
     * when the player leaves the title screen seeds the random numbers and the
     * trainer ID. A test run keeps it at 0, so that each run is the same. */
    if ((REG_TM1CNT_H & TIMER_ENABLE) && Test_SavePath() == NULL)
        REG_TM1CNT_L = (u16)(t2 >> 4);

    REG_VCOUNT = CTR_GBA_HEIGHT;
    REG_DISPSTAT |= DISPSTAT_VBLANK;
    REG_IF |= INTR_FLAG_VBLANK;
    Wide_BeginVBlank();
    if (REG_IME && (REG_IE & INTR_FLAG_VBLANK) && gIntrTable[FIRERED_INTR_VBLANK] != NULL)
        gIntrTable[FIRERED_INTR_VBLANK]();
    Wide_EndVBlank();
    REG_DISPSTAT &= ~DISPSTAT_VBLANK;
    REG_IF &= ~INTR_FLAG_VBLANK;
    REG_VCOUNT = 0;
    t3 = CtrPlatform_Ticks();

    Bottom_Step();
    sTimes[TIME_MENU] += CtrPlatform_Ticks() - t3;
    Save_Flush();
    Extras_Step();
    Test_Step(CtrPlatform_TopPicture(), CTR_TOP_WIDTH * CTR_TOP_HEIGHT);
    sTimes[draw ? TIME_PICTURE : TIME_LINES] += t1 - t0;
    sTimes[TIME_COPY] += t2 - t1;
    sTimes[TIME_VBLANK] += t3 - t2;
    sDrawn += draw;
    if (sReportStart == 0)
        sReportStart = t3;
    else if (++sSteps == 60)
        ReportTimes(t3);

    CtrPlatform_EndFrame(draw && !held);
    QuitIfClosed();
    REG_KEYINPUT = Bottom_Keys(Test_Keys(CtrPlatform_GbaKeys())) ^ KEYS_MASK;
    sStepEnd = CtrPlatform_Ticks();
}

/* ── Start and soft reset ─────────────────────────────────────────────────── */

/* All the game's variables lie between these (game_begin.s, game_end.s). */
extern u8 __ctr_game_data[], __ctr_game_data_end[];
extern u8 __ctr_game_bss[], __ctr_game_bss_end[];
static u8 *sDataAtStart;
static jmp_buf sAgbMainEntry;

static void ResetHardware(void)
{
    REG_KEYINPUT = KEYS_MASK;
    RegisterRamReset(RESET_ALL);
    REG_IE = 0;
    REG_IF = 0;
    REG_DISPSTAT = 0;
    REG_IME = 1;
    INTR_CHECK = 0;
    /* The GBA's four tone channels, at the mixer's rate. */
    cgb_audio_init(CTR_AUDIO_RATE);
}

/*
 * The game's own reset (A+B+START+SELECT, and after the credits). On the GBA
 * the BIOS clears the memory and jumps to the start of the cartridge; here the
 * game's variables go back to their start-up values, and AgbMain is entered
 * again. The save mirror, the scripts and the songs stay loaded.
 */
void SoftReset(u32 resetFlags)
{
    (void)resetFlags;
    Save_Flush();
    /* The game looks at the buttons held, so with them still down it would
     * reset again at once. */
    do
    {
        Test_Step(CtrPlatform_TopPicture(), CTR_TOP_WIDTH * CTR_TOP_HEIGHT);
        CtrPlatform_EndFrame(false);
        QuitIfClosed();
    } while (Test_Keys(CtrPlatform_GbaKeys()) != 0);
    Test_Log("soft reset\n");
    Bottom_Reset();
    Wide_Reset();

    memcpy(__ctr_game_data, sDataAtStart, __ctr_game_data_end - __ctr_game_data);
    memset(__ctr_game_bss, 0, __ctr_game_bss_end - __ctr_game_bss);
    longjmp(sAgbMainEntry, 1);
}

void CtrGame_Init(void)
{
    size_t dataSize = __ctr_game_data_end - __ctr_game_data;

    /* gScriptCmdTable and gSongTable point into these regions: without them
     * the game would run zeroes as scripts and songs. */
    if (!CtrScripts_Init())
        CtrPlatform_Fatal("script bundle missing (romfs:/scripts)");
    if (!CtrSongs_Init())
        CtrPlatform_Fatal("song bundle missing (romfs:/sound)");
    Test_Init();
    Port_SaveInit();
    Extras_Load();

    sDataAtStart = malloc(dataSize);
    if (sDataAtStart == NULL)
        CtrPlatform_Fatal("out of memory");
    memcpy(sDataAtStart, __ctr_game_data, dataSize);

    /* A soft reset comes back here. */
    setjmp(sAgbMainEntry);
    ResetHardware();
    AgbMain();
    CtrPlatform_Fatal("AgbMain returned");
}
