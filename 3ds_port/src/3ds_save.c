/*
 * The save file: the cartridge's 128 KiB flash on the SD card.
 *
 * A bridge unit: game headers and the C library, no libctru. The flash is
 * mirrored in FLASH_BASE, so the game reads and verifies in memory, and each
 * write puts only its own range into the file. The game keeps two save slots
 * and writes them in turn, so a write cut short costs the newer slot at worst;
 * rewriting the whole file every time would put both at risk.
 *
 * The game programs most sectors whole, but the last of a slot byte by byte.
 * Whole sectors are on the card when the call returns, so that an error reaches
 * the game's own "save error" screen. Single bytes gather in one open file,
 * closed at the end of the frame (Save_Flush).
 *
 * The range-by-range scheme and the treatment of files longer than the flash
 * follow Emerald 3DS's 3ds_port/src/3ds_compat.c (Zallax and contributors,
 * https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0); the byte
 * gathering is this port's.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "global.h"
#include "gba/flash_internal.h"
#include "port_platform.h"
#include "port_log.h"
#include "3ds_test.h"

#define SAVE_DIR  "sdmc:/3ds/pokefirered"
#define SAVE_PATH SAVE_DIR "/pokefirered.sav"
/* Bytes other programs may add after the flash image (mGBA's clock is 16). */
#define SAVE_TRAILER_MAX 512

static const char *sPath = SAVE_PATH;
static FILE *sFile;
static long sPosition;
static bool sAvailable;
/* A gathered write failed after the game was told it had worked: the next
 * write reports it. */
static bool sLateFailure;

void Port_SaveInit(void)
{
    FILE *file;
    long size = -1;
    size_t flashBytes;
    bool loaded;

    memset(FLASH_BASE, 0xFF, sizeof(FLASH_BASE));
    sAvailable = false;
    if (Test_SavePath() != NULL)
        sPath = Test_SavePath();

    mkdir("sdmc:/3ds", 0777);
    mkdir(SAVE_DIR, 0777);
    file = fopen(sPath, "rb");
    if (file == NULL)
    {
        /* Created by the first save, not by starting the game. */
        sAvailable = errno == ENOENT;
        PORT_LOG("save: %s\n", sAvailable ? "none yet" : "the SD card cannot be read");
        return;
    }
    if (fseek(file, 0, SEEK_END) == 0)
        size = ftell(file);
    if (size > (long)(sizeof(FLASH_BASE) + SAVE_TRAILER_MAX))
    {
        /* Another game's save: never written to. */
        fclose(file);
        PORT_LOG("save: %ld bytes is not a FireRed save,\nsaving is off\n", size);
        return;
    }
    flashBytes = size > (long)sizeof(FLASH_BASE) ? sizeof(FLASH_BASE) : (size_t)(size < 0 ? 0 : size);
    loaded = size >= 0 && fseek(file, 0, SEEK_SET) == 0
          && fread(FLASH_BASE, 1, flashBytes, file) == flashBytes;
    fclose(file);
    if (!loaded)
    {
        memset(FLASH_BASE, 0xFF, sizeof(FLASH_BASE));
        PORT_LOG("save: could not be read, saving is off\n");
        return;
    }
    sAvailable = true;
    PORT_LOG("save: loaded, %ld bytes\n", size);
}

bool Port_SaveIsAvailable(void)
{
    return sAvailable;
}

/* Opens the file for writing, whole: a new or short one is filled up from the
 * mirror, so that no write leaves a hole. */
static bool OpenForWriting(void)
{
    long size;

    if (sFile != NULL)
        return true;
    sFile = fopen(sPath, "r+b");
    if (sFile == NULL && errno == ENOENT)
        sFile = fopen(sPath, "w+b");
    if (sFile == NULL)
        return false;
    if (fseek(sFile, 0, SEEK_END) != 0 || (size = ftell(sFile)) < 0)
        goto fail;
    if (size < (long)sizeof(FLASH_BASE))
    {
        size_t missing = sizeof(FLASH_BASE) - (size_t)size;

        if (fwrite(FLASH_BASE + size, 1, missing, sFile) != missing)
            goto fail;
        size = sizeof(FLASH_BASE);
    }
    sPosition = size;
    return true;

fail:
    fclose(sFile);
    sFile = NULL;
    return false;
}

/* Puts everything written so far on the card. */
bool Save_Flush(void)
{
    bool ok = true;

    if (sFile != NULL)
    {
        ok = !ferror(sFile);
        if (fclose(sFile) != 0)
            ok = false;
        sFile = NULL;
        if (!ok)
        {
            sLateFailure = true;
            PORT_LOG("save: writing to the SD card failed\n");
        }
    }
    return ok;
}

u16 Port_WriteFlash(u32 offset, const void *data, u32 size)
{
    if (!sAvailable || offset >= sizeof(FLASH_BASE) || size > sizeof(FLASH_BASE) - offset)
        return 1;
    if (sLateFailure)
    {
        sLateFailure = false;
        return 1;
    }
    if (!OpenForWriting())
    {
        PORT_LOG("save: cannot open the save file (%d)\n", errno);
        return 1;
    }
    /* Seeking empties the file's buffer, so bytes in a row must not. */
    if (sPosition != (long)offset && fseek(sFile, (long)offset, SEEK_SET) != 0)
        return 1;
    if (fwrite(data, 1, size, sFile) != size)
    {
        sPosition = -1;
        return 1;
    }
    sPosition = (long)(offset + size);
    if (size > 1 && !Save_Flush())
    {
        sLateFailure = false;   /* reported right here */
        return 1;
    }
    memmove(FLASH_BASE + offset, data, size);
    return 0;
}
