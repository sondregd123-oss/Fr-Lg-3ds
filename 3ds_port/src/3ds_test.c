/*
 * Scripted test runs. Does nothing unless sdmc:/3ds/pokefirered/test/script.txt
 * exists; then the buttons come from the script and the game writes pictures
 * and timings beside it, so that a run needs nobody at the console. The save
 * goes to test/test.sav, never to the player's file.
 *
 * One command a line, in order of their game step (60 a second):
 *     120 keys 001        hold these buttons from here on (KEYINPUT bits, hex)
 *     130 keys 0
 *     600 shot title      write the top screen to title.bin (CtrPlatform_TopPicture)
 *     610 touch 40,200    touch the bottom screen here from here on
 *     614 touch off
 *     650 menu party      write the 320x240 touch menu to party.bin (RGB565,
 *                         columns from left to right, each from the bottom up)
 *     900 quit
 *
 * A bridge unit: game headers and the C library, no libctru.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "3ds_bottom.h"
#include "3ds_platform.h"
#include "3ds_test.h"

#define TEST_DIR "sdmc:/3ds/pokefirered/test/"

struct Command
{
    u32 step;
    char verb[8];
    char argument[24];
};

static struct Command sCommands[2048];
static u32 sCount, sNext, sStep;
static u16 sKeys;
static bool sTouched;
static int sTouchX, sTouchY;
static bool sActive, sQuit;

bool Test_Init(void)
{
    FILE *file = fopen(TEST_DIR "script.txt", "r");
    char line[96];

    if (file == NULL)
        return false;
    while (sCount < ARRAY_COUNT(sCommands) && fgets(line, sizeof(line), file) != NULL)
    {
        struct Command *c = &sCommands[sCount];
        unsigned long step;

        c->argument[0] = 0;
        if (sscanf(line, "%lu %7s %23s", &step, c->verb, c->argument) >= 2)
        {
            c->step = step;
            sCount++;
        }
    }
    fclose(file);
    remove(TEST_DIR "log.txt");
    sActive = true;
    Test_Log("script: %lu commands\n", (unsigned long)sCount);
    return true;
}

const char *Test_SavePath(void)
{
    return sActive ? TEST_DIR "test.sav" : NULL;
}

void Test_Log(const char *format, ...)
{
    FILE *file;
    va_list args;

    if (!sActive || (file = fopen(TEST_DIR "log.txt", "a")) == NULL)
        return;
    fprintf(file, "%lu: ", (unsigned long)sStep);
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fclose(file);
}

bool Test_NeedsPicture(void)
{
    for (u32 i = sNext; sActive && i < sCount && sCommands[i].step <= sStep; i++)
        if (strcmp(sCommands[i].verb, "shot") == 0)
            return true;
    return false;
}

static void WritePicture(const char *name, const u16 *pixels, u32 count)
{
    char path[80];
    FILE *file;

    snprintf(path, sizeof(path), TEST_DIR "%s.bin", name);
    file = fopen(path, "wb");
    if (file != NULL)
    {
        fwrite(pixels, sizeof(*pixels), count, file);
        fclose(file);
    }
    Test_Log("shot %s\n", name);
}

void Test_Step(const u16 *pixels, u32 count)
{
    if (!sActive)
        return;
    for (; sNext < sCount && sCommands[sNext].step <= sStep; sNext++)
    {
        const struct Command *c = &sCommands[sNext];

        if (strcmp(c->verb, "keys") == 0)
        {
            unsigned keys = 0;

            sscanf(c->argument, "%x", &keys);
            sKeys = keys;
        }
        else if (strcmp(c->verb, "shot") == 0)
            WritePicture(c->argument, pixels, count);
        else if (strcmp(c->verb, "menu") == 0)
            WritePicture(c->argument, Bottom_Canvas(), CTR_BOTTOM_WIDTH * CTR_BOTTOM_HEIGHT);
        else if (strcmp(c->verb, "touch") == 0)
            sTouched = sscanf(c->argument, "%d,%d", &sTouchX, &sTouchY) == 2;
        else if (strcmp(c->verb, "quit") == 0)
        {
            Test_Log("quit\n");
            sQuit = true;
        }
    }
    sStep++;
}

u16 Test_Keys(u16 held)
{
    return sActive ? sKeys : held;
}

bool Test_Touch(bool down, int *x, int *y)
{
    if (!sActive)
        return down;
    *x = sTouchX;
    *y = sTouchY;
    return sTouched;
}

bool Test_WantsToQuit(void)
{
    return sQuit;
}

void Test_LogStack(const uint32_t *from, const uint32_t *to)
{
    extern u8 __start__[];
    static char text[4096];
    int length = 0;

    if (!sActive)
        return;
    while (from < to && *from == 0)
        from++;
    for (; from < to && length < (int)sizeof(text) - 16; from++)
        if (*from >= (uintptr_t)__start__ && *from < (uintptr_t)__start__ + 0x400000 && (*from & 3) == 0)
            length += snprintf(text + length, sizeof(text) - length, " %lx", (unsigned long)*from);
    Test_Log("stuck; stack:%s\n", text);
}
