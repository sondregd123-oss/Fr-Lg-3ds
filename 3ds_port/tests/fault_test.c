/*
 * Checks the decoder of src/3ds_fault.c on one instruction of each kind the
 * game's code has. Runs on the PC: `make verify`.
 */
#include <stdio.h>
#include <string.h>

#include "3ds_fault.h"

static int sFailed;

/* r0 and up hold 0x1000, 0x2000, ... before; `change` lists what must change. */
static void Check(const char *text, uint32_t instruction, uint32_t far, bool skipped, int n, const uint32_t (*change)[2])
{
    uint32_t r[16], expected[16];
    bool result;

    for (int i = 0; i < 16; i++)
        r[i] = expected[i] = (i + 1) * 0x1000;
    for (int i = 0; i < n; i++)
        expected[change[i][0]] = change[i][1];
    if (skipped)
        expected[15] += 4;
    result = Fault_Skip(instruction, r, 0, far);
    if (result != skipped || memcmp(r, expected, sizeof(r)) != 0)
    {
        printf("fault_test: wrong for %s\n", text);
        sFailed++;
    }
}

#define SKIPS(text, instruction, far, ...) do { \
    static const uint32_t change[][2] = { __VA_ARGS__ }; \
    Check(text, instruction, far, true, sizeof(change) / sizeof(change[0]), change); } while (0)
#define REFUSES(text, instruction, far) Check(text, instruction, far, false, 0, NULL)

int main(void)
{
    SKIPS("ldr r3, [r0, #20]", 0xE5903014, 0x1014, { 3, 0 });
    SKIPS("ldrb r3, [r0, r1]", 0xE7D03001, 0x3000, { 3, 0 });
    SKIPS("ldr r3, [r0, r1, lsl #2]", 0xE7903101, 0x9000, { 3, 0 });
    SKIPS("ldr r3, [r0], #4", 0xE4903004, 0x1000, { 3, 0 }, { 0, 0x1004 });
    SKIPS("ldrb r3, [r0, #-1]!", 0xE5703001, 0xFFF, { 3, 0 }, { 0, 0xFFF });
    SKIPS("str r3, [r0, #-8]", 0xE5003008, 0xFF8, { 3, 0x4000 });
    SKIPS("ldrh r3, [r0, #18]", 0xE1D031B2, 0x1012, { 3, 0 });
    SKIPS("ldrsh r3, [r0, r1]", 0xE19030F1, 0x3000, { 3, 0 });
    SKIPS("strh r3, [r0], #2", 0xE0C030B2, 0x1000, { 0, 0x1002 });
    SKIPS("ldrd r4, r5, [r0, #8]", 0xE1C040D8, 0x1008, { 4, 0 }, { 5, 0 });
    SKIPS("strd r4, r5, [r0, #8], second word", 0xE1C040F8, 0x100C, { 4, 0x5000 });
    SKIPS("ldm r0!, {r1, r2, r3}", 0xE8B0000E, 0x1004, { 0, 0x100C }, { 1, 0 }, { 2, 0 }, { 3, 0 });
    SKIPS("stmdb r0!, {r1, r2}", 0xE9200006, 0xFF8, { 0, 0xFF8 });
    REFUSES("ldr r3, [r0, #20], another address", 0xE5903014, 0x1010);
    REFUSES("ldr pc, [r0]", 0xE590F000, 0x1000);
    REFUSES("ldm r0, {r1, pc}", 0xE8908002, 0x1000);
    REFUSES("add r0, r0, r1", 0xE0800001, 0x1000);
    printf(sFailed == 0 ? "fault_test: passed\n" : "fault_test: %d wrong\n", sFailed);
    return sFailed != 0;
}
