/* Jeopardy!'s state variables, for wii/tools/state_coverage.py (game.conf
   "state=" lines). The decomp declares them as plain s32s; the values and
   names here come from the code (func_800268CC's screen switch,
   func_8003124C's game flow) and from watching them change in the tests.
   Names ending in a number are values the code sets whose screen or step
   has not been identified yet. Not compiled. */

/* D_800560F8: the 2D screen drawn over the scene (func_800268CC). */
typedef enum JpScreen {
    SCR_NONE = 0,              /* no panel (between a clue and the board) */
    SCR_ANSWER_KEYBOARD = 1,   /* func_80024E88 */
    SCR_CORRECT_RESPONSE = 2,  /* "The correct response was" (func_80021B98) */
    SCR_BOARD_SELECT = 3,      /* "Player N selects" (func_80021E28) */
    SCR_WAGER = 4,             /* the wager keypad: a Daily Double, Final Jeopardy! */
    SCR_5 = 5,                 /* func_80022B60 */
    SCR_OPTIONS = 6,           /* the options menu */
    SCR_7 = 7,                 /* func_8001DA5C */
    SCR_8 = 8,                 /* func_8001E4A4 */
    SCR_OPT_RESPONSE_DISPLAY = 9,
    SCR_OPT_SOUND = 10,
    SCR_AFTER_SHOW = 11,       /* Continue With Same Settings, Configure New Game, Quit */
    SCR_OPT_PLAYERS = 12,      /* Player Settings */
    SCR_CHOOSE_PLAYER = 13,    /* "Player N: Choose your player" */
    SCR_14 = 14,               /* func_8001EDC4 */
    SCR_OPT_SKILL = 15,        /* Computer Opponents' Skill Level */
    SCR_OPT_DIFFICULTY = 16,   /* Question Difficulty Level */
    SCR_OPT_RESPONSE_ENTRY = 17,
    SCR_CLUE = 18,             /* the clue, its lockout and buzz time */
    SCR_FINAL_PRESS_TO_WAGER = 19, /* Final Jeopardy!: "Player N should press a key to begin entering his wager" */
    SCR_FINAL_RESPONSE_IN = 20, /* Final Jeopardy!: a response entered (func_80022524) */
    SCR_FINAL_PRESS_TO_ANSWER = 21, /* "... to begin entering his response" */
    SCR_LEGAL = 22,            /* the legal text at power-on */
    SCR_23 = 23,               /* func_8002239C */
    SCR_GAMETEK = 24,          /* the GameTek logo */
    SCR_25 = 25,               /* func_80023AE8 */
    SCR_FINAL_NOT_PLAYING = 26, /* Final Jeopardy! with a score below 0 */
    SCR_ENTER_NAME = 27,       /* "Player N: Enter your name" */
    SCR_28 = 28,               /* func_8001FF08 */
    SCR_FINAL_RESULTS = 29,    /* after Final Jeopardy! (func_800235CC) */
    SCR_30 = 30,               /* func_8001FEB4 */
    SCR_31 = 31,               /* func_8001BD34 */
    SCR_32 = 32,               /* func_8001FEB4 */
    SCR_33 = 33,               /* func_8001BF60 */
    SCR_SCENE_ONLY = 99        /* nothing over the scene: videos, the podiums */
} JpScreen;

/* D_80059998: the show's progress (func_8003124C and the tasks it starts). */
typedef enum JpPhase {
    PH_0 = 0,
    PH_TITLE_DONE = 1,         /* the title has ended */
    PH_OPTIONS = 2,            /* the options menu */
    PH_HOST_INTRO = 3,         /* the host introduces the show */
    PH_FIRST_SELECT = 4,       /* the first player selects */
    PH_SELECT = 5,             /* a player selects a clue */
    PH_NEXT_ROUND = 6,         /* Double Jeopardy!'s introduction */
    PH_FINAL = 8,              /* Final Jeopardy! starts */
    PH_DAILY_DOUBLE = 9,
    PH_10 = 10,
    PH_CLUE = 12,              /* a clue is read: lockout, then buzzers open */
    PH_13 = 13,
    PH_WRONG = 14,             /* a wrong response: the host's reaction (func_8002DEE8) */
    PH_15 = 15,
    PH_JUDGED = 16,            /* an answer has been submitted */
    PH_SHOW_START = 17,        /* On With The Show: the board flies in */
    PH_CLUE_OVER = 18,         /* the correct response shown */
    PH_19 = 19,
    PH_ANSWERING = 20,         /* the answer keyboard */
    PH_CPU_SUBMITS = 21,       /* a computer player enters its answer */
    PH_WAGER = 22,             /* a wager on the keypad (Daily Double, Final) */
    PH_CPU_WAGER_SUBMITS = 23,
    PH_CPU_SELECTS = 24,
    PH_DD_REVEAL = 25,         /* a Daily Double found */
    PH_FINAL_NEXT_PLAYER = 27, /* Final Jeopardy!: the next player's wager */
    PH_FINAL_RESULTS = 29,     /* the responses and wagers at the podiums */
    PH_CHAMPION = 30,          /* the champion, the host's goodbye */
    PH_FINAL_PRESS_TO_ANSWER = 31,
    PH_FINAL_PRESS_TO_WAGER = 32,
    PH_ROUND_OVER = 34,        /* the board is empty */
    PH_CATEGORIES_DONE = 35,
    PH_36 = 36,                /* Final Jeopardy!, after the responses */
    PH_37 = 37,                /* Final Jeopardy!, after the responses */
    PH_NOBODY_IN_FINAL = 38,   /* no positive score after Double Jeopardy! */
    PH_CATEGORIES = 39,        /* the categories are shown one by one */
    PH_AFTER_SHOW = 40,        /* the menu after the show */
    PH_BOOT = 42,              /* power-on to the title */
    PH_FINAL_ANSWERING = 43,   /* Final Jeopardy!: a key pressed for the response */
    PH_44 = 44,
    PH_45 = 45
} JpPhase;

/* D_80058858: the round. */
typedef enum JpRound {
    ROUND_JEOPARDY = 0,
    ROUND_DOUBLE_JEOPARDY = 1,
    ROUND_FINAL_JEOPARDY = 2
} JpRound;
