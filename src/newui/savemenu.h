#ifndef NEWUI_SAVEMENU_H
#define NEWUI_SAVEMENU_H

#include "types.h"

#define SAVEMENU_TILES 6

extern char g_savegameDesc[SAVEMENU_TILES][51];

extern void SaveMenu_KeepPicture(void);     /* To be called while the game is played. */
extern void SaveMenu_InitSaveLoad(bool save);
extern int SaveMenu_SaveLoad_Click(bool save);

#endif
