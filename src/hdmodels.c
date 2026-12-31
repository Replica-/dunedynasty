/** @file src/hdmodels.c Units drawn from pre-rendered 3D models instead of the game's sprites.
 *
 * renders/units.py makes the models of the vehicles and aircraft, and with
 * renders/make_sheets.py the pictures of them in gfx/units, from 32 directions each.
 * What is painted in the house's colours is there in plain shades, and the lower
 * half of the picture tells which parts those are; they get the house's own palette
 * entries, the ones its sprites are drawn with, so that the models match the other
 * units of the house, whatever the house colour option says.
 *
 * There are two sets: smooth ones, and ones made of voxels in gfx/units/voxel.
 *
 * Those on foot, the sandworm and the missiles keep their sprites.
 */

#include <allegro5/allegro.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "os/math.h"

#include "hdmodels.h"

#include "config.h"
#include "enhancement.h"
#include "os/common.h"
#include "file.h"
#include "map.h"
#include "newui/viewport.h"
#include "opendune.h"
#include "pool/pool.h"
#include "pool/pool_house.h"
#include "pool/pool_structure.h"
#include "pool/pool_unit.h"
#include "structure.h"
#include "table/hdmodels.h"
#include "replicamode.h"
#include "tithe.h"
#include "timer/timer.h"
#include "tools/coord.h"
#include "tools/encoded_index.h"
#include "unit.h"
#include "video/video_a5.h"

#define CELL 128
#define COLUMNS 16
#define DIRECTIONS 32
#define SHEET_W (COLUMNS * CELL)
#define PART_H (DIRECTIONS / COLUMNS * CELL)   /* A frame, or the turret. */
#define VIEW_HEIGHT 0.766f                     /* The models are seen from 50 degrees up. */

#define NUM_MODELS (2 * HD_NUM_MODELS)         /* The smooth ones, then the voxel ones. */

int g_hd_models = HD_MODELS_OFF;
int g_hd_models_cli = HD_MODELS_OFF;

static ALLEGRO_BITMAP *s_painted[NUM_MODELS][HOUSE_NEUTRAL];
static bool s_failed[NUM_MODELS];

static const HDModelInfo *
HDModels_Info(int model)
{
	return &s_models[model / HD_NUM_MODELS][model % HD_NUM_MODELS];
}

enum HDModelMode
HDModels_GetMode(void)
{
	const int mode = (g_hd_models_cli != HD_MODELS_OFF) ? g_hd_models_cli : g_hd_models;

	return (HD_MODELS_OFF <= mode && mode < HD_MODELS_NUM_MODES) ? (enum HDModelMode)mode : HD_MODELS_OFF;
}

void
HDModels_SetMode(enum HDModelMode mode)
{
	g_hd_models = mode;
	g_hd_models_cli = HD_MODELS_OFF;
}

void
HDModels_RefreshHouses(void)
{
	for (int i = 0; i < NUM_MODELS; i++) {
		for (int h = 0; h < HOUSE_NEUTRAL; h++) {
			if (s_painted[i][h] != NULL)
				al_destroy_bitmap(s_painted[i][h]);
			s_painted[i][h] = NULL;
		}
	}
}

void
HDModels_Uninit(void)
{
	HDModels_RefreshHouses();
	memset(s_failed, 0, sizeof(s_failed));
}

static int
HDModels_Parts(const HDModelInfo *info)
{
	return info->frames + (info->hasTurret ? 1 : 0);
}

/* The model u is drawn with, or -1. */
static int
HDModels_Find(const Unit *u)
{
	static const struct { enum UnitType type; const char *name; } names[] = {
		{ UNIT_CARRYALL,     "carryall" },
		{ UNIT_ORNITHOPTER,  "ornithopter" },
		{ UNIT_LAUNCHER,     "launcher" },
		{ UNIT_DEVIATOR,     "deviator" },
		{ UNIT_TANK,         "tank" },
		{ UNIT_SIEGE_TANK,   "siege_tank" },
		{ UNIT_DEVASTATOR,   "devastator" },
		{ UNIT_SONIC_TANK,   "sonic_tank" },
		{ UNIT_TRIKE,        "trike" },
		{ UNIT_RAIDER_TRIKE, "raider_trike" },
		{ UNIT_QUAD,         "quad" },
		{ UNIT_HARVESTER,    "harvester" },
		{ UNIT_MCV,          "mcv" },
		{ UNIT_FRIGATE,      "frigate" },
	};
	static int8 model[UNIT_MAX];
	static bool known = false;

	const enum HDModelMode mode = HDModels_GetMode();

	if (mode == HD_MODELS_OFF || u->o.type >= UNIT_MAX)
		return -1;

	if (!known) {
		known = true;
		memset(model, -1, sizeof(model));
		for (unsigned int i = 0; i < lengthof(names); i++) {
			for (int m = 0; m < HD_NUM_MODELS; m++) {
				if (strcmp(names[i].name, s_models[0][m].name) == 0)
					model[names[i].type] = (int8)m;
			}
		}
	}

	const int m = model[u->o.type];
	return (m >= 0 && mode == HD_MODELS_VOXEL) ? m + HD_NUM_MODELS : m;
}

static ALLEGRO_BITMAP *
HDModels_LoadSheet(int model)
{
	const HDModelInfo *info = HDModels_Info(model);
	char path[1024];
	ALLEGRO_STATE state;

	snprintf(path, sizeof(path), "%s/gfx/units/%s%s.png", g_dune_data_dir,
			(model >= HD_NUM_MODELS) ? "voxel/" : "", info->name);

	al_store_state(&state, ALLEGRO_STATE_NEW_BITMAP_PARAMETERS);
	al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
	ALLEGRO_BITMAP *bmp = al_load_bitmap_flags(path, ALLEGRO_NO_PREMULTIPLIED_ALPHA);
	al_restore_state(&state);

	if (bmp == NULL) {
		fprintf(stderr, "HD models: cannot load %s\n", path);
	} else if (al_get_bitmap_width(bmp) != SHEET_W || al_get_bitmap_height(bmp) != 2 * HDModels_Parts(info) * PART_H) {
		fprintf(stderr, "HD models: %s has the wrong size\n", path);
		al_destroy_bitmap(bmp);
		bmp = NULL;
	}

	return bmp;
}

/* The house's seven colours, from the darkest to the brightest. */
static void
HDModels_Ramp(enum HouseType houseID, unsigned char ramp[7][3])
{
	int lum[7];

	VideoA5_GetHouseRamp(houseID, ramp);

	for (int i = 0; i < 7; i++)
		lum[i] = 30 * ramp[i][0] + 59 * ramp[i][1] + 11 * ramp[i][2];

	for (int i = 1; i < 7; i++) {
		for (int j = i; j > 0 && lum[j] < lum[j - 1]; j--) {
			unsigned char c[3];
			const int l = lum[j];

			lum[j] = lum[j - 1];
			lum[j - 1] = l;
			memcpy(c, ramp[j], 3);
			memcpy(ramp[j], ramp[j - 1], 3);
			memcpy(ramp[j - 1], c, 3);
		}
	}
}

static void
HDModels_Paint(const ALLEGRO_LOCKED_REGION *from, const ALLEGRO_LOCKED_REGION *to, int h, unsigned char ramp[7][3])
{
	for (int y = 0; y < h; y++) {
		const unsigned char *src = (const unsigned char *)from->data + from->pitch * y;
		const unsigned char *mask = (const unsigned char *)from->data + from->pitch * (y + h);
		unsigned char *dst = (unsigned char *)to->data + to->pitch * y;

		memcpy(dst, src, 4 * SHEET_W);

		for (int x = 0; x < SHEET_W; x++) {
			const int m = mask[4 * x];

			if (m == 0)
				continue;

			/* Between two of the seven colours. */
			const int shade = src[4 * x] * 6;
			const int i = min(shade / 255, 5);
			const int f = shade - 255 * i;

			for (int c = 0; c < 3; c++) {
				const int paint = (ramp[i][c] * (255 - f) + ramp[i + 1][c] * f) / 255;

				dst[4 * x + c] = (unsigned char)((src[4 * x + c] * (255 - m) + paint * m) / 255);
			}
		}
	}
}

/* The model in the colours of the house, painted when it is first seen. */
static ALLEGRO_BITMAP *
HDModels_Get(int model, enum HouseType houseID)
{
	if (model < 0 || houseID >= HOUSE_NEUTRAL)
		return NULL;
	if (s_painted[model][houseID] != NULL || s_failed[model])
		return s_painted[model][houseID];

	s_failed[model] = true;   /* Not tried again and again. */

	const int h = HDModels_Parts(HDModels_Info(model)) * PART_H;
	ALLEGRO_BITMAP *sheet = HDModels_LoadSheet(model);

	if (sheet == NULL)
		return NULL;

	ALLEGRO_STATE state;

	al_store_state(&state, ALLEGRO_STATE_NEW_BITMAP_PARAMETERS);
	al_set_new_bitmap_format(ALLEGRO_PIXEL_FORMAT_ANY_WITH_ALPHA);
	al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
	ALLEGRO_BITMAP *bmp = al_create_bitmap(SHEET_W, h);
	al_restore_state(&state);

	if (bmp != NULL) {
		ALLEGRO_LOCKED_REGION *from = al_lock_bitmap(sheet, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);
		ALLEGRO_LOCKED_REGION *to = al_lock_bitmap(bmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

		if (from != NULL && to != NULL) {
			unsigned char ramp[7][3];

			HDModels_Ramp(houseID, ramp);
			HDModels_Paint(from, to, h, ramp);
			s_failed[model] = false;
		}

		if (from != NULL) al_unlock_bitmap(sheet);
		if (to != NULL) al_unlock_bitmap(bmp);

		if (s_failed[model]) {
			al_destroy_bitmap(bmp);
			bmp = NULL;
		}
	}

	al_destroy_bitmap(sheet);
	s_painted[model][houseID] = bmp;
	return bmp;
}

/* Which way it points, 0 to 255 clockwise from north; between the game's steps with smooth animation. */
static int
HDModels_Orientation(const dir24 *orient)
{
	if (enhancement_smooth_unit_animation != SMOOTH_UNIT_ANIMATION_ENABLE)
		return orient->current & 0xFF;

	/* As in Shape_DrawRemapRotate. */
	const double frame = Timer_GetUnitRotationFrame();
	int diff = orient->target - orient->current;

	if (diff > 128) diff -= 256;
	if (diff < -128) diff += 256;

	const int step = (abs(orient->speed) >= abs(diff)) ? diff : orient->speed;
	return (int)(orient->current + step * frame) & 0xFF;
}

/* The nearest of the directions there are pictures of. */
static int
HDModels_Direction(int orient256)
{
	return ((orient256 + 128 / DIRECTIONS) * DIRECTIONS / 256) % DIRECTIONS;
}

static void
HDModels_DrawPart(ALLEGRO_BITMAP *bmp, int part, int orient256, ALLEGRO_COLOR tint, float cx, float cy, float size)
{
	const int d = HDModels_Direction(orient256);

	al_draw_tinted_scaled_bitmap(bmp, tint, (d % COLUMNS) * CELL, part * PART_H + (d / COLUMNS) * CELL, CELL, CELL,
			cx - size / 2, cy - size / 2, size, size, 0);
}

/* The frame, and the turret with the shadow it casts on it; scale is in pixels for each of the game's. */
static void
HDModels_DrawModel(ALLEGRO_BITMAP *bmp, int model, const Unit *u, float x, float y, float scale, ALLEGRO_COLOR tint, bool turret)
{
	const HDModelInfo *info = HDModels_Info(model);
	const float size = info->size * scale;
	const int hull = HDModels_Orientation(&u->orientation[0]);

	HDModels_DrawPart(bmp, 0, hull, tint, x, y, size);
	if (!turret || !info->hasTurret)
		return;

	/* Turned about the pivot with the hull as it is drawn, not as it is. */
	const float a = HDModels_Direction(hull) * (2.0f * 3.14159265f / DIRECTIONS);
	const int gun = HDModels_Orientation(&u->orientation[1]);

	/* Pushed back by its last shot, from where it points. */
	const float b = HDModels_Direction(gun) * (2.0f * 3.14159265f / DIRECTIONS);
	const float kick = 2.0f * Unit_TurretKick(u);
	const float tx = x - (info->pivot * sinf(a) + kick * sinf(b)) * scale;
	const float ty = y + (info->pivot * cosf(a) + kick * cosf(b)) * VIEW_HEIGHT * scale;

	HDModels_DrawPart(bmp, info->frames, gun, al_map_rgba(0, 0, 0, 110), tx + 0.6f * scale, ty + 0.9f * scale, size);
	HDModels_DrawPart(bmp, info->frames, gun, tint, tx, ty, size);
}

bool
HDModels_DrawUnit(const Unit *u, float x, float y, bool turret, bool highlight)
{
	const int model = HDModels_Find(u);
	ALLEGRO_BITMAP *bmp = HDModels_Get(model, Unit_GetHouseID(u));

	if (bmp == NULL)
		return false;

	/* While it is being destroyed, already burnt as its wreck will be. */
	const bool dying = (u->spriteOffset < 0 && g_table_unitInfo[u->o.type].destroyedSpriteID != 0);
	const ALLEGRO_COLOR tint = dying ? al_map_rgb_f(0.34f, 0.30f, 0.27f) : al_map_rgb(255, 255, 255);

	/* The ground is a shade darker beside it, as under the game's own sprites. */
	HDModels_DrawPart(bmp, 0, HDModels_Orientation(&u->orientation[0]), al_map_rgba(0, 0, 0, 110),
			x + 0.6f, y + 1.2f, HDModels_Info(model)->size);
	HDModels_DrawModel(bmp, model, u, x, y, 1.0f, tint, turret);

	if (highlight) {
		/* Twice as bright, as in VideoA5_DrawShape. */
		al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_ONE);
		HDModels_DrawModel(bmp, model, u, x, y, 1.0f, tint, turret);
		al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
	}

	return true;
}

bool
HDModels_DrawAirUnit(const Unit *u, float x, float y, int shadow, bool crate)
{
	const int model = HDModels_Find(u);
	const enum HouseType houseID = (g_replicaMode && u->o.type == UNIT_FRIGATE) ? Tithe_FrigateHouse(u) : Unit_GetHouseID(u);
	ALLEGRO_BITMAP *bmp = HDModels_Get(model, houseID);

	if (bmp == NULL)
		return false;

	static const int beat[4] = { 2, 1, 0, 1 };   /* As the sprites of the ornithopter. */
	const HDModelInfo *info = HDModels_Info(model);
	const int orient = HDModels_Orientation(&u->orientation[0]);
	int frame = 0;

	if (u->o.type == UNIT_ORNITHOPTER)
		frame = beat[u->spriteOffset & 3];
	else if (crate)
		frame = 1;

	if (shadow > 0)
		HDModels_DrawPart(bmp, frame, orient, al_map_rgba(0, 0, 0, shadow), x + 1, y + 3, info->size);

	HDModels_DrawPart(bmp, frame, orient, al_map_rgb(255, 255, 255), x, y, info->size);
	return true;
}

ALLEGRO_BITMAP *
HDModels_CopyUnit(const Unit *u)
{
	const int model = HDModels_Find(u);
	ALLEGRO_BITMAP *bmp = HDModels_Get(model, Unit_GetHouseID(u));

	if (bmp == NULL)
		return NULL;

	ALLEGRO_STATE state;
	ALLEGRO_TRANSFORM identity;
	const int size = min((int)HDModels_Info(model)->size * HD_WRECK_SCALE, HD_WRECK_MAX);

	al_store_state(&state, ALLEGRO_STATE_TARGET_BITMAP | ALLEGRO_STATE_BLENDER | ALLEGRO_STATE_TRANSFORM | ALLEGRO_STATE_NEW_BITMAP_PARAMETERS);
	al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP);

	ALLEGRO_BITMAP *dst = al_create_bitmap(size, size);

	if (dst != NULL) {
		al_set_target_bitmap(dst);
		al_identity_transform(&identity);
		al_use_transform(&identity);
		al_clear_to_color(al_map_rgba(0, 0, 0, 0));
		al_set_separate_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA, ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_INVERSE_ALPHA);
		HDModels_DrawModel(bmp, model, u, size / 2, size / 2, HD_WRECK_SCALE, al_map_rgb(255, 255, 255),
				u->spriteOffset >= 0);   /* The game drops the turret of a dying tank. */
	}

	al_restore_state(&state);
	return dst;
}

/*--------------------------------------------------------------*/

bool g_debugTestHDModels = false;

/* --test-hd-models: one of every unit that has a model, and more siege tanks, about the
 * player's base.  Screenshots of them standing, one highlighted; driving off; and some
 * of them destroyed.  Then the option goes to off, voxel and smooth, and the colours made anew.
 */
void
HDModels_DebugTest(void)
{
	static const enum UnitType types[] = {
		UNIT_TANK, UNIT_SIEGE_TANK, UNIT_LAUNCHER, UNIT_DEVIATOR, UNIT_SONIC_TANK, UNIT_DEVASTATOR,
		UNIT_TRIKE, UNIT_RAIDER_TRIKE, UNIT_QUAD, UNIT_HARVESTER, UNIT_MCV, UNIT_SIEGE_TANK,
		UNIT_CARRYALL, UNIT_ORNITHOPTER, UNIT_FRIGATE,
	};
	static int stage = 0;
	static int64_t start;
	static Unit *unit[lengthof(types)];
	static uint16 at[lengthof(types)];
	static const int num = lengthof(types);

	const int64_t t = g_timerGame - start;
	PoolFindStruct find;

	if (stage == 0) {
		const Structure *s = Structure_FindFirst(&find, g_playerHouseID, STRUCTURE_CONSTRUCTION_YARD);
		int n = 0;

		if (s == NULL)
			exit(1);

		House_Get_ByIndex(g_playerHouseID)->unitCountMax += (uint16)num;

		/* Every other tile outwards from the construction yard. */
		for (int ring = 2; ring < 12 && n < num; ring += 2) {
			for (int dy = -ring; dy <= ring && n < num; dy += 2) {
				for (int dx = -ring; dx <= ring && n < num; dx += 2) {
					tile32 p = s->o.position;

					if (abs(dx) != ring && abs(dy) != ring)
						continue;

					p.x += dx * 256;
					p.y += dy * 256;
					if (!Map_IsValidPosition(Tile_PackTile(p)))
						continue;

					unit[n] = Unit_Create(UNIT_INDEX_INVALID, types[n], g_playerHouseID, Tile_Center(p), (int8)(n * 37));
					if (unit[n] != NULL)
						at[n++] = Tile_PackTile(p);
				}
			}
		}

		if (n < num)
			exit(1);

		start = g_timerGame;
		stage = 1;
	} else if (stage == 1 && t > 30) {
		unit[1]->o.flags.s.isHighlighted = true;
		unit[1]->blinkHouse = g_playerHouseID;
		unit[1]->blinkCounter = 32;
		VideoA5_CaptureScreenshot();
		stage = 2;
	} else if (stage == 2 && t > 90) {
		/* Each to where another was. */
		for (int i = 0; i < 12; i++) {
			Unit_Server_SetAction(unit[i], ACTION_MOVE);
			Unit_SetDestination(unit[i], Tools_Index_Encode(at[(i + 5) % 12], IT_TILE));
		}
		stage = 3;
	} else if (stage == 3 && t > 200) {
		VideoA5_CaptureScreenshot();
		stage = 4;
	} else if (stage == 4 && t > 270) {
		for (int i = 0; i < 12; i += 2)
			Unit_Damage(unit[i], 5000, 0);
		stage = 5;
	} else if (stage == 5 && t > 340) {
		VideoA5_CaptureScreenshot();
		stage = 6;
	} else if (stage == 6 && t > 480) {
		HDModels_SetMode(HD_MODELS_OFF);
		VideoA5_RebuildPlayerHouse();
		stage = 7;
	} else if (stage == 7 && t > 520) {
		HDModels_SetMode(HD_MODELS_VOXEL);
		stage = 8;
	} else if (stage == 8 && t > 560) {
		HDModels_SetMode(HD_MODELS_SMOOTH);
		stage = 9;
	} else if (stage == 9 && t > 600) {
		exit(0);
	}
}
