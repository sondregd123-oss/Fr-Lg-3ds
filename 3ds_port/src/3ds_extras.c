/*
 * The optional settings of the bottom screen's EXTRAS and CHEATS pages, and the
 * clock and the light of day and night.
 *
 * A bridge unit. The settings are not part of the game's save, which has no room
 * for them: they are lines of "key=number" in sdmc:/3ds/pokefirered/settings.txt,
 * written a moment after the last change.
 *
 * The settings, what they do and the colours of the hours are those of Emerald
 * 3DS's 3ds_port/src/3ds_extras.c, 3ds_settings.c and 3ds_daynight.c (Zallax and
 * contributors, https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
 * Changes: FireRed has no clock of its own, so the hour is the console's, and a
 * faster day is reckoned from it rather than kept in a file; no sun, shadows or
 * lit windows.
 */

#include <stdio.h>
#include <string.h>

#include "global.h"
#include "overworld.h"
#include "port_extras.h"
#include "3ds_extras.h"
#include "3ds_platform.h"
#include "3ds_test.h"

#define SETTINGS_PATH "sdmc:/3ds/pokefirered/settings.txt"
#define TEST_PATH     "sdmc:/3ds/pokefirered/test/settings.txt"
#define SAVE_AFTER    90 /* steps */

static const char *const sOffOn[] = { "OFF", "ON" };
static const char *const sDayNight[] = { "OFF", "AUTO", "MORNING", "SUNSET", "NIGHT" };
static const char *const sClockSpeeds[] = { "1X", "6X", "12X", "24X", "60X", "120X" };
static const char *const sSpeeds[] = { "1X", "1.5X", "2X", "3X", "4X" };
static const char *const sEncounterRates[] = { "NORMAL", "OFF", "1/4", "1/2", "2X" };
static const char *const sShinyOdds[] = { "1/8192", "1/4096", "1/1024", "1/256", "1/64", "ALWAYS" };

#define VALUES(list) list, ARRAY_COUNT(list)
static const struct { const char *name, *key; const char *const *values; int count; } sExtras[EXTRA_COUNT] = {
    [EXTRA_DAY_NIGHT]      = { "DAY / NIGHT", "day_night", VALUES(sDayNight) },
    [EXTRA_CLOCK_SPEED]    = { "CLOCK SPEED", "clock_speed", VALUES(sClockSpeeds) },
    [EXTRA_RUN_INDOORS]    = { "RUN INDOORS", "run_indoors", VALUES(sOffOn) },
    [EXTRA_FIELD_HMS]      = { "HMS WITHOUT MOVE", "field_hms", VALUES(sOffOn) },
    [EXTRA_REPEL_PROMPT]   = { "REPEL PROMPT", "repel_prompt", VALUES(sOffOn) },
    [EXTRA_SPEED]          = { "SPEED", "speed", VALUES(sSpeeds) },
    [EXTRA_INFINITE_TMS]   = { "INFINITE TMS", "infinite_tms", VALUES(sOffOn) },
    [EXTRA_EXP_CATCH]      = { "EXP FOR CATCHING", "exp_catch", VALUES(sOffOn) },
    [EXTRA_EXP_SHARE]      = { "PARTY EXP SHARE", "exp_share", VALUES(sOffOn) },
    [EXTRA_TRADE_EVO]      = { "TRADE EVO LV. 40", "trade_evo", VALUES(sOffOn) },
    [EXTRA_ENCOUNTER_RATE] = { "WILD ENCOUNTERS", "encounter_rate", VALUES(sEncounterRates) },
    [EXTRA_SHINY_ODDS]     = { "SHINY ODDS", "shiny_odds", VALUES(sShinyOdds) },
    [EXTRA_ALWAYS_CATCH]   = { "ALWAYS CATCH", "always_catch", VALUES(sOffOn) },
    [EXTRA_INFINITE_MONEY] = { "INFINITE MONEY", "infinite_money", VALUES(sOffOn) },
};

/* The port's, not the game's: a soft reset leaves them. */
static u8 sValues[EXTRA_COUNT];
static u32 sUnsaved; /* steps until the settings are written, 0: they are */

static void Apply(void)
{
    static const u8 halves[] = { 2, 3, 4, 6, 8 };

    CtrPlatform_SetSpeed(halves[sValues[EXTRA_SPEED]]);
}

void Extras_Read(const char *path, const char *newPath)
{
    char line[64], key[24];
    int value;
    FILE *file = fopen(path, "r");

    /* Switched off between the old file's end and the new one's name. */
    if (file == NULL)
        file = fopen(newPath, "r");
    if (file == NULL)
        return;
    while (fgets(line, sizeof(line), file) != NULL)
        if (sscanf(line, "%23[a-z_]=%d", key, &value) == 2)
            for (int i = 0; i < EXTRA_COUNT; i++)
                if (strcmp(key, sExtras[i].key) == 0 && value >= 0 && value < sExtras[i].count)
                    sValues[i] = value;
    fclose(file);
    Apply();
}

void Extras_Load(void)
{
    /* A test run is the same whatever the player has chosen. */
    if (Test_SavePath() == NULL)
        Extras_Read(SETTINGS_PATH, SETTINGS_PATH ".new");
}

static void Write(void)
{
    static char text[EXTRA_COUNT * 24];
    int length = 0;

    for (int i = 0; i < EXTRA_COUNT; i++)
        length += snprintf(text + length, sizeof(text) - length, "%s=%d\n", sExtras[i].key, sValues[i]);
    CtrPlatform_WriteText(Test_SavePath() == NULL ? SETTINGS_PATH : TEST_PATH, text);
}

void Extras_Step(void)
{
    if (sUnsaved != 0 && --sUnsaved == 0)
        Write();
}

void Extras_Flush(void)
{
    if (sUnsaved != 0)
        Write();
    sUnsaved = 0;
}

void Extras_Set(int extra, int value)
{
    sValues[extra] = value;
    sUnsaved = SAVE_AFTER;
    Apply();
}

int Extras_Count(int extra)
{
    return sExtras[extra].count;
}

const char *Extras_Name(int extra)
{
    return sExtras[extra].name;
}

const char *Extras_Value(int extra)
{
    return sExtras[extra].values[sValues[extra]];
}

bool Extras_IsSwitch(int extra)
{
    return sExtras[extra].values == sOffOn;
}

int Port_Extra(int extra)
{
    return sValues[extra];
}

int Port_SoundDue(void)
{
    return CtrPlatform_StepCounts();
}

/* ── Day and night ────────────────────────────────────────────────────────── */

int Extras_Minute(void)
{
    static const u8 rates[] = { 1, 6, 12, 24, 60, 120 };

    switch (sValues[EXTRA_DAY_NIGHT])
    {
    case 2: return 6 * 60;
    case 3: return 17 * 60 + 30;
    case 4: return 23 * 60;
    case 1: return (int)(CtrPlatform_Seconds() * rates[sValues[EXTRA_CLOCK_SPEED]] / 60 % (24 * 60));
    }
    return (int)(CtrPlatform_Seconds() / 60 % (24 * 60));
}

bool Extras_Light(uint8_t light[3][32])
{
    /* Percent of red, green and blue, and how much of the moon's blue. */
    static const struct { u16 minute; u8 part[3], moon; } hours[] = {
        { 0,    {  66,  74,  92 }, 6 },
        { 120,  {  66,  74,  92 }, 6 },
        { 240,  {  96,  94,  88 }, 0 },
        { 480,  {  96,  94,  88 }, 0 },
        { 600,  { 100, 100, 100 }, 0 },
        { 900,  { 100, 100, 100 }, 0 },
        { 1020, { 100,  80,  65 }, 0 },
        { 1080, { 100,  80,  65 }, 0 },
        { 1200, {  66,  74,  92 }, 6 },
        { 1440, {  66,  74,  92 }, 6 },
    };
    static const u8 moonlight[3] = { 70, 92, 136 }; /* of 255 */
    static u8 sLight[3][32];
    static int sLightFor = -1;
    int minute, i = 1;

    if (sValues[EXTRA_DAY_NIGHT] == 0 || !IsMapTypeOutdoors(gMapHeader.mapType))
        return false;
    minute = Extras_Minute();
    if (minute >= 600 && minute <= 900)
        return false;
    if (minute != sLightFor)
    {
        float t, moon;

        while (minute >= hours[i].minute)
            i++;
        t = (float)(minute - hours[i - 1].minute) / (hours[i].minute - hours[i - 1].minute);
        t = t * t * (3 - 2 * t);
        moon = (hours[i - 1].moon + (hours[i].moon - hours[i - 1].moon) * t) / 100;
        for (int c = 0; c < 3; c++)
        {
            float part = (hours[i - 1].part[c] + (hours[i].part[c] - hours[i - 1].part[c]) * t) / 100;

            /* Black stays black: the screen fades to it. */
            for (int v = 0; v < 32; v++)
                sLight[c][v] = (u8)(v * part * (1 - moon) + min(v, 31 * moonlight[c] / 255.0f) * moon + 0.5f);
        }
        sLightFor = minute;
    }
    memcpy(light, sLight, sizeof(sLight));
    return true;
}
