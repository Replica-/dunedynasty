/** @file src/autosave.h Saves the game by itself: at the start of a mission, and every few minutes. */

#ifndef AUTOSAVE_H
#define AUTOSAVE_H

#include <stdbool.h>

extern bool g_auto_save;        /* [game] auto_save (default on). */

extern void AutoSave_Tick(void);

#endif /* AUTOSAVE_H */
