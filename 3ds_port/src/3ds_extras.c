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
#include "battle.h"
#include "characters.h"
#include "data.h"
#include "event_data.h"
#include "item.h"
#include "main.h"
#include "overworld.h"
#include "party_menu.h"
#include "pokedex.h"
#include "pokemon.h"
#include "script_pokemon_util.h"
#include "sound.h"
#include "string_util.h"
#include "constants/items.h"
#include "constants/moves.h"
#include "constants/pokedex.h"
#include "constants/songs.h"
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

static const char *const sVisible[] = { "OFF", "FEW", "SOME", "MANY" };
static const char *const sPockets[] = { "ITEMS", "KEY ITEMS", "POK~ BALLS", "TMS AND HMS", "BERRIES" };
static const char *const sCounts[] = { "1", "5", "10", "50", "99" };
static const char *const sGive[] = { "GIVE" }, *const sDo[] = { "DO IT" };

#define VALUES(list) list, ARRAY_COUNT(list)
#define ACTION(text) NULL, text, 0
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
    [EXTRA_VISIBLE_WILD]   = { "VISIBLE WILD", "visible_wild", VALUES(sVisible) },
    [EXTRA_IVS_EVS]        = { "IVS AND EVS", "ivs_evs", VALUES(sOffOn) },
    [EXTRA_MOVE_SPLIT]     = { "PHYS/SPEC SPLIT", "move_split", VALUES(sOffOn) },
    [EXTRA_WILD_LIST]      = { "AREA WILD LIST", "wild_list", VALUES(sOffOn) },
    [EXTRA_REPEL_STEPS]    = { "REPEL STEPS", "repel_steps", VALUES(sOffOn) },
    [EXTRA_INSTANT_VICTORY] = { "INSTANT VICTORY", "instant_victory", VALUES(sOffOn) },
    [EXTRA_FAST_EGGS]      = { "FAST EGGS", "fast_eggs", VALUES(sOffOn) },
    [EXTRA_GIVE_POCKET]    = { "POCKET", NULL, VALUES(sPockets) },
    [EXTRA_GIVE_ITEM]      = { "ITEM", NULL, NULL, 1 }, /* as many as the pocket has */
    [EXTRA_GIVE_COUNT]     = { "HOW MANY", NULL, VALUES(sCounts) },
    [EXTRA_GIVE]           = { "PUT IN THE BAG", ACTION(sGive) },
    [EXTRA_HEAL]           = { "HEAL THE PARTY", ACTION(sDo) },
    [EXTRA_DEX_KANTO]      = { "FILL KANTO DEX", ACTION(sDo) },
    [EXTRA_DEX_NATIONAL]   = { "OPEN NATIONAL DEX", ACTION(sDo) },
    [EXTRA_DEX_FULL]       = { "FILL NATIONAL DEX", ACTION(sDo) },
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
                if (sExtras[i].key != NULL && strcmp(key, sExtras[i].key) == 0 && value >= 0 && value < sExtras[i].count)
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
        if (sExtras[i].key != NULL)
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
    if (extra == EXTRA_GIVE_POCKET)
        sValues[EXTRA_GIVE_ITEM] = 0;
    if (sExtras[extra].key == NULL)
        return;
    sUnsaved = SAVE_AFTER;
    Apply();
}

/* ── Things to do ─────────────────────────────────────────────────────────── */

/* The nth item of the chosen pocket, and how many it has. */
static u16 GiveItem(int n, int *count)
{
    u16 found = ITEM_NONE;

    *count = 0;
    for (u16 item = 1; item < ITEMS_COUNT; item++)
    {
        const u8 *name = ItemId_GetName(item);

        if (ItemId_GetPocket(item) == sValues[EXTRA_GIVE_POCKET] + 1 && name[0] != CHAR_QUESTION_MARK && name[0] != EOS
         && (*count)++ == n)
            found = item;
    }
    return found;
}

const uint8_t *Extras_ItemName(void)
{
    static u8 name[ITEM_NAME_LENGTH + MOVE_NAME_LENGTH + 4];
    int count;
    u16 item = GiveItem(sValues[EXTRA_GIVE_ITEM], &count);
    u8 *end = StringCopy(name, ItemId_GetName(item));

    if (item >= ITEM_TM01 && item <= ITEM_HM08)
    {
        *end++ = CHAR_SPACE;
        StringCopy(end, gMoveNames[ItemIdToBattleMoveId(item)]);
    }
    return name;
}

static bool Give(void)
{
    static const u8 counts[] = { 1, 5, 10, 50, 99 };
    int count, quantity = counts[sValues[EXTRA_GIVE_COUNT]];
    u16 item = GiveItem(sValues[EXTRA_GIVE_ITEM], &count);

    if (item == ITEM_NONE)
        return false;
    /* One of each is all that the game ever gives. */
    if (ItemId_GetPocket(item) == POCKET_KEY_ITEMS || item >= ITEM_HM01)
    {
        quantity = 1;
        if (CheckBagHasItem(item, 1))
            return false;
    }
    return AddBagItem(item, quantity);
}

static void FillPokedex(int last)
{
    for (int i = 1; i <= last; i++)
    {
        GetSetPokedexFlag(i, FLAG_SET_SEEN);
        GetSetPokedexFlag(i, FLAG_SET_CAUGHT);
    }
}

bool Extras_IsAction(int extra)
{
    return sExtras[extra].count == 0;
}

/* Only while the player walks about (3ds_bottom.c). The game keeps it when it is
 * saved. */
void Extras_Act(int extra)
{
    bool done = true;

    switch (extra)
    {
    case EXTRA_GIVE:         done = Give(); break;
    case EXTRA_HEAL:         HealPlayerParty(); break;
    case EXTRA_DEX_KANTO:    FillPokedex(KANTO_DEX_COUNT); break;
    case EXTRA_DEX_FULL:     FillPokedex(NATIONAL_DEX_COUNT); /* fall through */
    case EXTRA_DEX_NATIONAL: EnableNationalPokedex(); break;
    }
    PlaySE(done ? SE_SUCCESS : SE_FAILURE);
}

int Extras_Count(int extra)
{
    int count = sExtras[extra].count;

    if (extra == EXTRA_GIVE_ITEM)
        GiveItem(0, &count);
    return count;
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

#include "3ds_move_categories.inc"

int Port_MoveCategory(int move, int type)
{
    /* Both sides of a link battle go by the same rules. */
    if (sValues[EXTRA_MOVE_SPLIT] && !(gMain.inBattle && (gBattleTypeFlags & BATTLE_TYPE_LINK)))
        return sMoveCategories[move];
    return IS_TYPE_PHYSICAL(type) ? PORT_PHYSICAL : IS_TYPE_SPECIAL(type) ? PORT_SPECIAL : PORT_STATUS;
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
