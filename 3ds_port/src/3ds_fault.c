/*
 * The GBA can read and write near address 0: its BIOS is there, reads give some
 * value and writes do nothing. The game does it in places, mostly in a sprite or
 * task that runs once more after its screen's memory was freed. On the 3DS such
 * an access ends the program.
 *
 * The places found are guarded in the game's code (patches/pokefirered). This is
 * the net under them: a handler for the game thread's data aborts that takes an
 * access below FAULT_LIMIT as a read of 0 or a write to nothing, and goes on
 * after it. Any other fault is reported as usual.
 *
 * Emulators (Azahar) make such accesses read 0 by themselves and never get here.
 * On a console the kernel calls the handler if Luma3DS's own exception screens
 * are enabled, which is its default.
 */

#include "3ds_fault.h"

static uint32_t ShiftedRegister(uint32_t instruction, const uint32_t *r, uint32_t cpsr)
{
    uint32_t value = r[instruction & 15];
    uint32_t amount = (instruction >> 7) & 31;

    if ((instruction & 15) == 15)
        value += 8;
    switch ((instruction >> 5) & 3)
    {
    case 0:
        return value << amount;
    case 1:
        return amount != 0 ? value >> amount : 0;
    case 2:
        return (uint32_t)((int32_t)value >> (amount != 0 ? amount : 31));
    default:
        if (amount == 0) /* RRX */
            return (((cpsr >> 29) & 1) << 31) | (value >> 1);
        return (value >> amount) | (value << (32 - amount));
    }
}

static uint32_t CountBits(uint32_t bits)
{
    uint32_t n = 0;

    for (; bits != 0; bits &= bits - 1)
        n++;
    return n;
}

bool Fault_Skip(uint32_t instruction, uint32_t *r, uint32_t cpsr, uint32_t far)
{
    uint32_t rn = (instruction >> 16) & 15, rd = (instruction >> 12) & 15;
    uint32_t base = r[rn] + (rn == 15 ? 8 : 0);
    bool before = (instruction >> 24) & 1, up = (instruction >> 23) & 1;
    bool writeback = (instruction >> 21) & 1, load = (instruction >> 20) & 1;
    uint32_t offset, moved, address;
    bool two = false;

    if ((instruction >> 28) == 15)
        return false;
    if (((instruction >> 25) & 7) == 4) /* LDM, STM */
    {
        uint32_t size = CountBits(instruction & 0xFFFF) * 4;
        uint32_t first = up ? base + (before ? 4 : 0) : base - size + (before ? 0 : 4);

        if (size == 0 || (far & ~3u) - (first & ~3u) >= size || (load && (instruction >> 15 & 1)))
            return false;
        for (uint32_t i = 0; load && i < 15; i++)
            if (instruction >> i & 1)
                r[i] = 0;
        /* A base in the list has been loaded instead. */
        if (writeback && !(load && (instruction >> rn & 1)))
            r[rn] = up ? base + size : base - size;
        r[15] += 4;
        return true;
    }

    if (((instruction >> 26) & 3) == 1) /* LDR, LDRB, STR, STRB */
    {
        bool byRegister = (instruction >> 25) & 1;

        if (byRegister && (instruction & 0x10))
            return false;
        offset = byRegister ? ShiftedRegister(instruction, r, cpsr) : (instruction & 0xFFF);
    }
    else if (((instruction >> 25) & 7) == 0 && (instruction & 0x90) == 0x90 && (instruction & 0x60) != 0)
    {
        /* LDRH, LDRSH, LDRSB, STRH; LDRD and STRD, which have the load bit clear */
        offset = (instruction >> 22) & 1 ? ((instruction >> 4) & 0xF0) | (instruction & 15) : r[instruction & 15];
        two = !load && (instruction & 0x40);
        if (two)
            load = !(instruction & 0x20);
    }
    else
        return false;

    moved = up ? base + offset : base - offset;
    address = before ? moved : base;
    if ((far != address && !(two && far == address + 4)) || rn == 15 || (load && rd + two >= 15))
        return false;
    if (!before || writeback)
        r[rn] = moved;
    if (load)
        r[rd] = 0;
    if (load && two)
        r[rd + 1] = 0;
    r[15] += 4;
    return true;
}

#ifdef __3DS__
#include <3ds.h>

static ERRF_ExceptionData sException;
static u8 sHandlerStack[0x1000] __attribute__((aligned(8)));
static volatile u32 sCount, sLastPc;
/* How far past the faulting instruction the kernel's pc is (libctru: "may need
 * to be adjusted"), once a first fault has told. */
static u32 sPcAhead;
static bool sPcAheadKnown;

/* Back to the program with these registers. */
static __attribute__((naked, noreturn)) void Resume(const CpuRegisters *regs)
{
    (void)regs;
    __asm__ volatile(
        "ldr r1, [r0, #64]\n"
        "msr cpsr_fs, r1\n"
        "ldmia r0, {r0-r12, sp, lr, pc}\n");
}

/* Runs on its own stack in place of the faulting thread. The floating-point
 * registers are still the program's, so nothing here may use them. */
static __attribute__((noreturn, target("general-regs-only")))
void OnException(ERRF_ExceptionInfo *info, CpuRegisters *regs)
{
    if (info->type == ERRF_EXCEPTION_DATA_ABORT && info->far < FAULT_LIMIT && !(regs->cpsr & 0x20))
    {
        u32 *r = (u32 *)regs; /* r0-r12, sp, lr, pc in order */
        u32 pc = regs->pc;

        /* Until the distance is known the first instruction that fits is taken:
         * the ones after it may read the same address, the ones before it would
         * have faulted earlier. */
        for (int ahead = sPcAheadKnown ? (int)sPcAhead : 8; ahead >= 0; ahead -= 4)
        {
            r[15] = pc - ahead;
            if (Fault_Skip(*(const u32 *)r[15], r, regs->cpsr, info->far))
            {
                sPcAhead = ahead;
                sPcAheadKnown = true;
                sLastPc = pc - ahead;
                sCount++;
                Resume(regs);
            }
            if (sPcAheadKnown)
                break;
        }
        r[15] = pc;
    }
    ERRF_ExceptionHandler(info, regs);
}

void Fault_Init(void)
{
    threadOnException(OnException, sHandlerStack + sizeof(sHandlerStack), &sException);
}

uint32_t Fault_Count(uint32_t *lastPc)
{
    *lastPc = sLastPc;
    return sCount;
}
#endif
