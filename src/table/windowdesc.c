/** @file src/table/windowdesc.c WindowDesc file table. */

#include "enum_string.h"
#include "types.h"

#include "../gui/widget.h"
#include "../input/scancode.h"

WindowDesc g_optionsWindowDesc = {
	/* index       */ 16,
	/* stringID    */ STR_DUNE_II_THE_BATTLE_FOR_ARRAKIS,
	/* addArrows   */ false,
	/* widgetCount */ 7,
	{ /* widgets */
		{ /* 0 */
		/* stringID      */ STR_LOAD_A_GAME,
		/* offsetX       */ 12,
		/* offsetY       */ 20,
		/* width         */ 184,
		/* height        */ 13,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 1 */
		/* stringID      */ STR_SAVE_THIS_GAME,
		/* offsetX       */ 12,
		/* offsetY       */ 34,
		/* width         */ 184,
		/* height        */ 13,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 2 */
		/* stringID      */ STR_GAME_CONTROLS,
		/* offsetX       */ 12,
		/* offsetY       */ 48,
		/* width         */ 184,
		/* height        */ 13,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 3 */
		/* stringID      */ STR_RESTART_SCENARIO,
		/* offsetX       */ 12,
		/* offsetY       */ 62,
		/* width         */ 184,
		/* height        */ 13,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 4 */
		/* stringID      */ STR_PICK_ANOTHER_HOUSE,
		/* offsetX       */ 12,
		/* offsetY       */ 76,
		/* width         */ 184,
		/* height        */ 13,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 5 */
		/* stringID      */ STR_CONTINUE_GAME,
		/* offsetX       */ 12,
		/* offsetY       */ 90,
		/* width         */ 184,
		/* height        */ 13,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ SCANCODE_ESCAPE,
		},
		{ /* 6 */
		/* stringID      */ STR_QUIT_PLAYING,
		/* offsetX       */ 12,
		/* offsetY       */ 104,
		/* width         */ 184,
		/* height        */ 13,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		}
	}
};

/* The layout is in menubar.c (s_controls). */
WindowDesc g_gameControlWindowDesc = {
	/* index       */ WINDOWID_GAME_CONTROLS,
	/* stringID    */ STR_GAME_CONTROLS,
	/* addArrows   */ false,
	/* widgetCount */ 5,
	{ /* widgets */
		{ /* 0 */
		/* stringID      */ -10, /* Music state. */
		/* offsetX       */ 128, /* Was 152, but 128 matches v1.0. */
		/* offsetY       */ 22,
		/* width         */ 46,  /* Was 80. */
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 1 */
		/* stringID      */ -11, /* Sound state. */
		/* offsetX       */ 128, /* Was 152, but 128 matches v1.0. */
		/* offsetY       */ 39,
		/* width         */ 46,  /* Was 80. */
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 2 */
		/* stringID      */ -12, /* Game speed. */
		/* offsetX       */ 128, /* Was 152, but 128 matches v1.0. */
		/* offsetY       */ 56,
		/* width         */ 104, /* Was 80. */
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 3 */
		/* stringID      */ -13, /* Hints state */
		/* offsetX       */ 128, /* Was 152, but 128 matches v1.0. */
		/* offsetY       */ 73,
		/* width         */ 46,  /* Was 80. */
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 4 */
		/* stringID      */ -14, /* Subtitle state */
		/* offsetX       */ 128, /* Was 152, but 128 matches v1.0. */
		/* offsetY       */ 90,
		/* width         */ 46,  /* Was 80. */
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 5 */
		/* stringID      */ STR_NULL,
		/* offsetX       */ 0,
		/* offsetY       */ 0,
		/* width         */ 0,
		/* height        */ 0,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		}
	}
};

WindowDesc g_yesNoWindowDesc = {
	/* index       */ 18,
	/* stringID    */ STR_ARE_YOU_SURE_YOU_WANT_TO_QUIT_PLAYING,
	/* addArrows   */ false,
	/* widgetCount */ 2,
	{ /* widgets */
		{ /* 0 */
		/* stringID      */ STR_YES,
		/* offsetX       */ 8,
		/* offsetY       */ 30,
		/* width         */ 72,
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 1 */
		/* stringID      */ STR_NO,
		/* offsetX       */ 224,
		/* offsetY       */ 30,
		/* width         */ 72,
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 2 */
		/* stringID      */ STR_NULL,
		/* offsetX       */ 0,
		/* offsetY       */ 0,
		/* width         */ 0,
		/* height        */ 0,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 3 */
		/* stringID      */ STR_NULL,
		/* offsetX       */ 0,
		/* offsetY       */ 0,
		/* width         */ 0,
		/* height        */ 0,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 4 */
		/* stringID      */ STR_NULL,
		/* offsetX       */ 0,
		/* offsetY       */ 0,
		/* width         */ 0,
		/* height        */ 0,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 5 */
		/* stringID      */ STR_NULL,
		/* offsetX       */ 0,
		/* offsetY       */ 0,
		/* width         */ 0,
		/* height        */ 0,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 6 */
		/* stringID      */ STR_NULL,
		/* offsetX       */ 0,
		/* offsetY       */ 0,
		/* width         */ 0,
		/* height        */ 0,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		}
	}
};

WindowDesc g_saveLoadWindowDesc = {
	/* index       */ 17,
	/* stringID    */ STR_SELECT_A_SAVED_GAME_TO_LOAD,
	/* addArrows   */ true,
	/* widgetCount */ 7,
	{ /* widgets */
		{ /* 0: a tile, drawn by newui/savemenu.c. */
		/* stringID      */ -1,
		/* offsetX       */ 11,
		/* offsetY       */ 18,
		/* width         */ 86,
		/* height        */ 64,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 1: a tile, drawn by newui/savemenu.c. */
		/* stringID      */ -2,
		/* offsetX       */ 101,
		/* offsetY       */ 18,
		/* width         */ 86,
		/* height        */ 64,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 2: a tile, drawn by newui/savemenu.c. */
		/* stringID      */ -3,
		/* offsetX       */ 191,
		/* offsetY       */ 18,
		/* width         */ 86,
		/* height        */ 64,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 3: a tile, drawn by newui/savemenu.c. */
		/* stringID      */ -4,
		/* offsetX       */ 11,
		/* offsetY       */ 84,
		/* width         */ 86,
		/* height        */ 64,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 4: a tile, drawn by newui/savemenu.c. */
		/* stringID      */ -5,
		/* offsetX       */ 101,
		/* offsetY       */ 84,
		/* width         */ 86,
		/* height        */ 64,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 5: a tile, drawn by newui/savemenu.c. */
		/* stringID      */ -6,
		/* offsetX       */ 191,
		/* offsetY       */ 84,
		/* width         */ 86,
		/* height        */ 64,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ 0,
		},
		{ /* 6 */
		/* stringID      */ STR_CANCEL,
		/* offsetX       */ 181,
		/* offsetY       */ 151,
		/* width         */ 96,
		/* height        */ 15,
		/* labelStringID */ STR_NULL,
		/* shortcut2     */ SCANCODE_ESCAPE,
		}
	}
};
