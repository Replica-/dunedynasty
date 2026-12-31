/** @file src/autosave.h Saves the game by itself: at the start of a mission, and every few minutes. */

#ifndef AUTOSAVE_H
#define AUTOSAVE_H

#include <stddef.h>
#include <stdbool.h>

extern bool g_auto_save;        /* [game] auto_save (default on). */

extern void AutoSave_Tick(void);
extern void AutoSave_Describe(char *buf, size_t len);     /* A name for the game as it is now. */

#endif /* AUTOSAVE_H */
