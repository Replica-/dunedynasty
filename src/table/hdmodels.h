/** @file src/table/hdmodels.h The sheets in gfx/units.  Written by renders/make_sheets.py. */

typedef struct HDModelInfo {
	const char *name;
	int frames;             /* Of its animation. */
	bool hasTurret;         /* Drawn on its own, after the frames. */
	float size;             /* Of a cell, in the game's pixels. */
	float pivot;            /* How far behind the middle the turret turns. */
} HDModelInfo;

#define HD_NUM_MODELS 14

/* The smooth ones, and those made of voxels, in the same order. */
static const HDModelInfo s_models[2][HD_NUM_MODELS] = {
	{
		{ "carryall", 2, false, 27.0f, -0.955f },
		{ "devastator", 1, false, 19.0f, 0.000f },
		{ "deviator", 1, false, 17.0f, -0.180f },
		{ "frigate", 1, false, 30.0f, 0.039f },
		{ "harvester", 1, false, 18.0f, 0.537f },
		{ "launcher", 1, false, 17.0f, -0.180f },
		{ "mcv", 1, false, 18.0f, -0.154f },
		{ "ornithopter", 3, false, 25.0f, -1.828f },
		{ "quad", 1, false, 18.0f, 0.191f },
		{ "raider_trike", 1, false, 16.0f, 0.071f },
		{ "siege_tank", 1, true, 19.0f, 1.292f },
		{ "sonic_tank", 1, false, 17.0f, -0.009f },
		{ "tank", 1, true, 17.0f, 0.462f },
		{ "trike", 1, false, 16.0f, 0.071f },
	}, {
		{ "carryall", 2, false, 24.0f, 0.000f },
		{ "devastator", 1, true, 23.0f, 0.000f },
		{ "deviator", 1, true, 19.0f, 0.000f },
		{ "frigate", 1, false, 32.0f, 0.000f },
		{ "harvester", 1, false, 26.0f, 0.000f },
		{ "launcher", 1, true, 19.0f, 0.000f },
		{ "mcv", 1, false, 28.0f, 0.000f },
		{ "ornithopter", 3, false, 25.0f, 0.000f },
		{ "quad", 1, false, 19.0f, 0.000f },
		{ "raider_trike", 1, false, 17.0f, 0.000f },
		{ "siege_tank", 1, true, 24.0f, 0.000f },
		{ "sonic_tank", 1, true, 19.0f, 0.000f },
		{ "tank", 1, true, 20.0f, 0.000f },
		{ "trike", 1, false, 17.0f, 0.000f },
	},
};
