/** @file src/hdmodels.h Units drawn from pre-rendered 3D models instead of the game's sprites. */

#ifndef HDMODELS_H
#define HDMODELS_H

#include <stdbool.h>
#include "types.h"

struct ALLEGRO_BITMAP;
struct Unit;

#define HD_WRECK_SCALE 2       /* Pixels of a wreck's bitmap for each of the game's... */
#define HD_WRECK_MAX 64        /* ... and at most across. */

enum HDModelMode {
	HD_MODELS_OFF,
	HD_MODELS_SMOOTH,
	HD_MODELS_VOXEL,

	HD_MODELS_NUM_MODES
};

extern int g_hd_models;        /* [graphics] hd_models, an HDModelMode (default off). */
extern int g_hd_models_cli;    /* --hd-models, --voxel-models: for this run only, until changed in the menu. */

extern enum HDModelMode HDModels_GetMode(void);
extern void HDModels_SetMode(enum HDModelMode mode);

extern void HDModels_RefreshHouses(void);  /* The house colours have changed. */
extern void HDModels_Uninit(void);

/* Draws u centred on (x, y) of the viewport; false if it has no model, or they are off. */
extern bool HDModels_DrawUnit(const struct Unit *u, float x, float y, bool turret, bool highlight);

/* The same for those that fly; shadow is how dark theirs is on the ground, 0 to 255. */
extern bool HDModels_DrawAirUnit(const struct Unit *u, float x, float y, int shadow, bool crate);

/* The unit as it is now in a bitmap of its own, for its wreck; NULL if it has no model. */
extern struct ALLEGRO_BITMAP *HDModels_CopyUnit(const struct Unit *u);

extern bool g_debugTestHDModels;       /* From --test-hd-models: all the models about the base, screenshots, then quit. */
extern void HDModels_DebugTest(void);  /* Server logic, with --test-hd-models. */

#endif /* HDMODELS_H */
