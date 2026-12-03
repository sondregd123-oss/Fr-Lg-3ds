#ifndef GUARD_PORT_EXTRAS_H
#define GUARD_PORT_EXTRAS_H

/*
 * The optional settings on the EXTRAS and CHEATS pages of the bottom screen's
 * options (src/3ds_extras.c), as the game's code asks for them. All of them are 0
 * until the player changes them, and at 0 the game is the GBA's.
 */

enum
{
    EXTRA_DAY_NIGHT,      /* off, by the clock, or always morning, sunset, night */
    EXTRA_CLOCK_SPEED,    /* 1X, 6X, 12X, 24X, 60X, 120X */
    EXTRA_RUN_INDOORS,
    EXTRA_FIELD_HMS,      /* the badge and the HM do, no Pokemon has to know the move */
    EXTRA_REPEL_PROMPT,   /* another when one wears off? */
    EXTRA_SPEED,          /* 1X, 1.5X, 2X, 3X, 4X */
    EXTRA_INFINITE_TMS,
    EXTRA_EXP_CATCH,
    EXTRA_EXP_SHARE,      /* for the whole party */
    EXTRA_TRADE_EVO,      /* at level 40 */
    EXTRA_ENCOUNTER_RATE, /* normal, off, a quarter, half, twice */
    EXTRA_SHINY_ODDS,     /* 1/8192, 1/4096, 1/1024, 1/256, 1/64, always */
    EXTRA_ALWAYS_CATCH,
    EXTRA_INFINITE_MONEY,
    EXTRA_VISIBLE_WILD,   /* off, few, some, many */
    EXTRA_IVS_EVS,        /* on the summary */
    EXTRA_MOVE_SPLIT,     /* physical or special by the move */
    EXTRA_WILD_LIST,      /* on the bottom screen's map */
    EXTRA_REPEL_STEPS,
    EXTRA_INSTANT_VICTORY,
    EXTRA_FAST_EGGS,
    /* What to give, not kept; and from GIVE on not settings but things done. */
    EXTRA_GIVE_POCKET,
    EXTRA_GIVE_ITEM,
    EXTRA_GIVE_COUNT,
    EXTRA_GIVE,
    EXTRA_HEAL,
    EXTRA_DEX_KANTO,
    EXTRA_DEX_NATIONAL,
    EXTRA_DEX_FULL,
    EXTRA_COUNT
};

int Port_Extra(int extra);
/* Whether this step of the game plays sound: when the game runs faster than the
 * console, the music does not. */
int Port_SoundDue(void);

/* What a move of this type hits with; neither for the type ???. */
enum { PORT_PHYSICAL, PORT_SPECIAL, PORT_STATUS };
int Port_MoveCategory(int move, int type);

/* Between wild_encounter.c and the rest. */
void Port_VisibleWild(void);
unsigned short Port_WildHeader(void);
unsigned char Port_WildAreGhosts(void);
#ifdef PORTABLE
u32 Port_WildPersonality(void);
#endif

#endif
