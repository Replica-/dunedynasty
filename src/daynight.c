/** @file src/daynight.c Day and night, with shadows and headlights.
 *
 * One full day and night takes DAYNIGHT_CYCLE_SECONDS of game time.  By day the
 * units and buildings cast shadows that swing round with the sun and grow long
 * at dawn and dusk.  At night a dark blue layer covers the viewport and the
 * lights make holes in it: headlights in front of the vehicles, glows round
 * the buildings and the infantry, and flashes from explosions.  Night also
 * turns fog of war on, and in a sandstorm the units then see only what is
 * right next to them.
 *
 * Everything is drawn with the same chunky pixels as the rest of the game.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "daynight.h"

#include "common_a5.h"
#include "enhancement.h"
#include "fog.h"
#include "explosion.h"
#include "gui/gui.h"
#include "gui/widget.h"
#include "house.h"
#include "map.h"
#include "newui/viewport.h"
#include "pool/pool.h"
#include "pool/pool_house.h"
#include "pool/pool_structure.h"
#include "pool/pool_unit.h"
#include "relief.h"
#include "replicamode.h"
#include "sandstorm.h"
#include "sprites.h"
#include "shape.h"
#include "structure.h"
#include "table/widgetinfo.h"
#include "terrain.h"
#include "tithe.h"
#include "timer/timer.h"
#include "tools/coord.h"
#include "unit.h"
#include "video/prim.h"
#include "video/video_a5.h"

bool g_day_night = true;
float g_debugTimeOfDay = -1.0f;
bool g_debugTestDayNight = false;

#define TICKS_PER_SECOND 60
#define PI_F 3.14159265f

/* Where the phases are in the cycle, 0 to 1.  The game starts in the morning. */
#define PHASE_START 0.15f
#define PHASE_DAWN_BEGIN 0.94f      /* Dawn runs from here, through 1 = 0, to PHASE_DAY_BEGIN. */
#define PHASE_DAY_BEGIN 0.06f
#define PHASE_DUSK_BEGIN 0.46f
#define PHASE_NIGHT_BEGIN 0.54f

static float
DN_Smooth(float t)
{
	t = (t < 0.0f) ? 0.0f : (t > 1.0f) ? 1.0f : t;
	return t * t * (3.0f - 2.0f * t);
}

static float
DN_Clamp01(float v)
{
	return (v < 0.0f) ? 0.0f : (v > 1.0f) ? 1.0f : v;
}

bool
DayNight_Active(void)
{
	return g_day_night;
}

/* The phase, with the days that have gone by added to it. */
static double
DN_Days(void)
{
	if (g_debugTimeOfDay >= 0.0f)
		return g_debugTimeOfDay;

	const double t = (double)(g_timerGame - g_tickScenarioStart) / ((double)TICKS_PER_SECOND * DAYNIGHT_CYCLE_SECONDS);

	return PHASE_START + ((t < 0.0) ? 0.0 : t);
}

float
DayNight_Phase(void)
{
	return (float)fmod(DN_Days(), 1.0);
}

static float
DN_DaylightAt(float p)
{
	if (p >= PHASE_DAWN_BEGIN || p < PHASE_DAY_BEGIN) {
		const float r = (p >= PHASE_DAWN_BEGIN) ? p - PHASE_DAWN_BEGIN : p + (1.0f - PHASE_DAWN_BEGIN);

		return DN_Smooth(r / ((1.0f - PHASE_DAWN_BEGIN) + PHASE_DAY_BEGIN));
	}

	if (p <= PHASE_DUSK_BEGIN)
		return 1.0f;

	if (p < PHASE_NIGHT_BEGIN)
		return 1.0f - DN_Smooth((p - PHASE_DUSK_BEGIN) / (PHASE_NIGHT_BEGIN - PHASE_DUSK_BEGIN));

	return 0.0f;
}

float
DayNight_Daylight(void)
{
	if (!g_day_night)
		return 1.0f;

	return DN_DaylightAt(DayNight_Phase());
}

bool
DayNight_IsNight(void)
{
	return g_day_night && DayNight_Daylight() < 0.5f;
}

const char *
DayNight_Name(void)
{
	const float d = DayNight_Daylight();
	const float p = DayNight_Phase();

	if (d >= 0.97f) return "Day";
	if (d <= 0.03f) return "Night";
	return (p > 0.3f && p < PHASE_DAWN_BEGIN) ? "Dusk" : "Dawn";
}

float
DayNight_VisionScale(void)
{
	if (!g_day_night)
		return 1.0f;

	return 0.6f + (4.0f / 3.0f - 0.6f) * DayNight_Daylight();
}

bool
DayNight_RadarHelpsLights(enum HouseType houseID)
{
	const House *h = (houseID < HOUSE_MAX) ? House_Get_ByIndex(houseID) : NULL;

	/* The same as House_Client_UpdateRadarState, which only keeps track of the player's. */
	return g_replicaMode && h != NULL
		&& (h->structuresBuilt & FLAG_STRUCTURE_OUTPOST) != 0
		&& h->powerProduction >= h->powerUsage;
}

int
DayNight_VisionLimit(void)
{
	if (!DayNight_IsNight())
		return 0;

	return (Sandstorm_GetStrength() >= 0.25f) ? 2 : 0;
}

/*--------------------------------------------------------------*/

/* Night turns fog of war on, and day gives the player's own setting back. */

static bool s_fogSaved = false;
static bool s_fogOriginal = false;

void
DayNight_RestoreFog(void)
{
	if (!s_fogSaved)
		return;

	enhancement_fog_of_war = s_fogOriginal;
	s_fogSaved = false;
}

void
DayNight_Tick(void)
{
	if (DayNight_IsNight()) {
		if (!s_fogSaved) {
			s_fogOriginal = enhancement_fog_of_war;
			s_fogSaved = true;
		}

		enhancement_fog_of_war = true;
	} else {
		DayNight_RestoreFog();
	}
}

/*--------------------------------------------------------------*/

/* The direction shadows fall, as a unit-ish vector, and how long they are. */
static void
DN_Sun(float *sx, float *sy, float *length)
{
	float p = DayNight_Phase();

	if (p >= PHASE_DAWN_BEGIN)
		p -= 1.0f;

	/* 0 at sunrise, 1 at sunset. */
	const float u = DN_Clamp01((p + (1.0f - PHASE_DAWN_BEGIN)) / (PHASE_NIGHT_BEGIN + (1.0f - PHASE_DAWN_BEGIN)));

	*sx = -cosf(PI_F * u);                          /* Left in the morning, right in the evening. */
	*sy = 0.55f;
	*length = 0.8f + 1.9f * (1.0f - sinf(PI_F * u)); /* Shortest at noon, long at the ends of the day. */
}

float
DayNight_ShadowStrength(void)
{
	const float d = DayNight_Daylight();

	return g_replicaMode ? DN_Smooth((d - 0.2f) / 0.8f) : d;
}

static void
DN_Viewport(int *w, int *h, int *ox, int *oy)
{
	const WidgetInfo *wi = &g_table_gameWidgetInfo[GAME_WIDGET_VIEWPORT];

	*w = wi->width;
	*h = wi->height;
	*ox = g_widgetProperties[WINDOWID_VIEWPORT].xBase;
	*oy = g_widgetProperties[WINDOWID_VIEWPORT].yBase;
}

static bool
DN_IsHidden(tile32 position)
{
	return g_mapVisible[Tile_PackTile(position)].fogOverlayBits == 0xF;
}

static bool
DN_IsSolidStructure(enum StructureType type)
{
	return !Structure_SharesPoolElement(type);
}

void
DayNight_DrawShadows(void)
{
	if (!g_day_night)
		return;

	const float d = DayNight_ShadowStrength();
	if (d < (g_replicaMode ? 0.01f : 0.08f))
		return;

	int w, h, ox, oy;
	DN_Viewport(&w, &h, &ox, &oy);

	float sx, sy, length;
	DN_Sun(&sx, &sy, &length);

	const unsigned char alpha = (unsigned char)(62.0f * d);   /* Faint: about half as dark as before. */

	if (!Prim_LayerBegin(PRIM_LAYER_SHADOW, w, h, 0, 0, 0, 0))
		return;

	/* The last shape wins, so shadows that overlap do not get darker. */
	Prim_SetBlend(PRIM_BLEND_REPLACE);

	PoolFindStruct find;

	/* Buildings: their shape swept along the shadow, or else their footprint. */
	for (const Structure *s = Structure_FindFirst(&find, HOUSE_INVALID, STRUCTURE_INVALID);
			s != NULL;
			s = Structure_FindNext(&find)) {
		if (s->o.flags.s.isNotOnMap || !DN_IsSolidStructure(s->o.type) || DN_IsHidden(s->o.position))
			continue;

		int x, y;
		if (!Map_IsPositionInViewport(s->o.position, &x, &y))
			continue;

		const XYSize *size = &g_table_structure_layoutSize[g_table_structureInfo[s->o.type].layout];
		const int tw = size->width, th = size->height;
		uint16 iconIDs[9];

		for (int i = 0; i < tw * th; i++)
			iconIDs[i] = g_map[Tile_PackTile(s->o.position) + i % tw + MAP_SIZE_MAX * (i / tw)].groundSpriteID;

		const float top = 6.0f + 3.5f * (float)((tw > th) ? tw : th);
		if (Relief_DrawShadow(iconIDs, tw, th, x, y, sx * length * top, sy * length * top, alpha / 255.0f))
			continue;

		const float height = 2.0f + 1.5f * (float)((tw > th) ? tw : th);   /* Low, just a short shadow beside the building. */
		const float dx = sx * length * height, dy = sy * length * height;
		const int steps = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));

		for (int i = 1; i <= steps; i++) {
			const float ox2 = dx * i / steps, oy2 = dy * i / steps;

			Prim_FillRect_RGBA(floorf(x + ox2), floorf(y + oy2), floorf(x + ox2) + tw * 16, floorf(y + oy2) + th * 16,
					0, 0, 0, alpha);
		}
	}

	/* ... but not on the buildings themselves. */
	for (const Structure *s = Structure_FindFirst(&find, HOUSE_INVALID, STRUCTURE_INVALID);
			s != NULL;
			s = Structure_FindNext(&find)) {
		if (s->o.flags.s.isNotOnMap || !DN_IsSolidStructure(s->o.type) || DN_IsHidden(s->o.position))
			continue;

		int x, y;
		if (!Map_IsPositionInViewport(s->o.position, &x, &y))
			continue;

		const XYSize *size = &g_table_structure_layoutSize[g_table_structureInfo[s->o.type].layout];

		for (int i = 0; i < size->width * size->height; i++) {
			const int tx = i % size->width, ty = i / size->width;
			const uint16 packed = Tile_PackTile(s->o.position) + tx + MAP_SIZE_MAX * ty;
			const uint16 iconID = g_map[packed].groundSpriteID;

			/* The ground that shows between the parts of a building is in the shadow too. */
			if (Viewport_IsOpenBuilding(packed, iconID, true)) {
				Prim_SetBlend(PRIM_BLEND_PUNCH);
				VideoA5_DrawOpenIcon(iconID, s->o.houseID, x + 16 * tx, y + 16 * ty);
				Prim_SetBlend(PRIM_BLEND_REPLACE);
			} else {
				Prim_FillRect_RGBA(x + 16 * tx, y + 16 * ty, x + 16 * tx + 16, y + 16 * ty + 16, 0, 0, 0, 0);
			}
		}
	}

	/* Units: their own shape, swept along the shadow. */
	Prim_BeginSilhouettes((unsigned char)(100.0f * d));      /* Small, so darker than those of buildings. */

	for (const Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
			u != NULL;
			u = Unit_FindNext(&find)) {
		const UnitInfo *ui = &g_table_unitInfo[u->o.type];

		if (u->o.flags.s.isNotOnMap || u->o.type == UNIT_SANDWORM || ui->movementType == MOVEMENT_WINGER)
			continue;

		if (DN_IsHidden(u->o.position))
			continue;

		int x, y;
		if (!Map_IsPositionInViewport(u->o.position, &x, &y))
			continue;

		const bool foot = (ui->movementType == MOVEMENT_FOOT);
		const float height = foot ? 2.5f : 4.0f;
		const float dx = sx * length * height, dy = sy * length * height;
		const int steps = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));

		x += (int16)g_table_tilediff[0][u->wobbleIndex].x;
		y += (int16)g_table_tilediff[0][u->wobbleIndex].y;

		for (int i = 1; i <= steps; i++)
			Viewport_DrawUnitShape(u, x + (int)floorf(dx * i / steps + 0.5f), y + (int)floorf(dy * i / steps + 0.5f));
	}

	Prim_EndSilhouettes();
	Prim_LayerEnd();
	Prim_LayerDraw(PRIM_LAYER_SHADOW, ox, oy);
}

/*--------------------------------------------------------------*/

enum LightKind {
	LIGHT_HEADLIGHT,
	LIGHT_FOOT,
	LIGHT_SQUAD,
	LIGHT_THRUSTERS,
	LIGHT_AIRCRAFT,
	LIGHT_BUILDING,
	LIGHT_EXPLOSION,
	LIGHT_MUZZLE
};

typedef struct Light {
	int x, y;
	float dx, dy;   /* Facing, for the headlights. */
	int size;       /* Buildings: the larger side, in tiles. */
	float strength; /* 0 to 1: lights that are just coming on are dim at first. */
	float range;    /* Beams and muzzle flashes: how far they reach, 1 is the usual. */
	enum LightKind kind;
} Light;

#define MAX_LIGHTS 400

/* How much further the beams of units reach while the radar of their house is on. */
#define RADAR_LIGHT_RANGE 1.2f

static Light s_lights[MAX_LIGHTS];
static int s_numLights;

static void
DN_AddLight(int x, int y, float dx, float dy, int size, enum LightKind kind)
{
	if (s_numLights >= MAX_LIGHTS)
		return;

	Light *l = &s_lights[s_numLights++];

	l->x = x; l->y = y; l->dx = dx; l->dy = dy; l->size = size; l->kind = kind;
	l->strength = 1.0f;
	l->range = 1.0f;
}

/* How far each house's lights have come back on, 0 to 1.  After a power cut
 * they come on again over a few seconds, building by building, not all at once;
 * when the power fails they go out quickly.
 */
#define POWER_ON_SECONDS 6.0f
#define POWER_OFF_SECONDS 0.7f

static float s_powerLevel[HOUSE_MAX];
static int64_t s_powerTicks = -1;

static void
DN_UpdatePower(void)
{
	const int64_t now = Timer_GetTicks();
	const float dt = (s_powerTicks < 0 || now < s_powerTicks) ? 1.0f : (float)(now - s_powerTicks) / 60.0f;

	s_powerTicks = now;

	for (int h = 0; h < HOUSE_MAX; h++) {
		const House *house = House_Get_ByIndex(h);
		const bool on = house != NULL && house->powerProduction >= house->powerUsage;

		if (on)
			s_powerLevel[h] = fminf(1.0f, s_powerLevel[h] + dt / POWER_ON_SECONDS);
		else
			s_powerLevel[h] = fmaxf(0.0f, s_powerLevel[h] - dt / POWER_OFF_SECONDS);
	}
}

/* A building's own light as the power comes back: each comes on at its own
 * moment, flickering at first, then steady.
 */
static float
DN_BuildingLight(const Structure *s)
{
	const float level = s_powerLevel[s->o.houseID < HOUSE_MAX ? s->o.houseID : 0];

	if (level >= 1.0f)
		return 1.0f;

	const uint32_t h = (uint32_t)(s->o.index + 1) * 2654435761u;
	const float start = 0.7f * ((h >> 8) & 0xFF) / 255.0f;     /* When, in the house's coming back on. */
	const float b = (level - start) / 0.3f;

	if (b <= 0.0f)
		return 0.0f;
	if (b >= 1.0f)
		return 1.0f;

	/* Flickering while it catches: off now and then, less as it steadies. */
	const uint32_t f = (uint32_t)(Timer_GetTicks() / 3) * 2246822519u + h;

	return ((f >> 24) / 255.0f < b * 1.3f) ? b : b * 0.2f;
}

/* Replica mode: every crew switches its lights on at a moment of its own in the
 * dusk, and off again in the dawn, and at another moment the next day.
 */
#define UNIT_LIGHT_FADE_SECONDS 0.6f

static float
DN_UnitLight(const Unit *u)
{
	if (!g_replicaMode)
		return 1.0f;

	/* Counted from the start of the dawn, so that the day does not change in the middle of it. */
	const double days = DN_Days() + (1.0 - PHASE_DAWN_BEGIN);
	const float p = (float)fmod(days, 1.0);
	const float dawn = (1.0f - PHASE_DAWN_BEGIN) + PHASE_DAY_BEGIN;
	const float dusk = PHASE_DUSK_BEGIN + (1.0f - PHASE_DAWN_BEGIN);
	const float fade = UNIT_LIGHT_FADE_SECONDS / DAYNIGHT_CYCLE_SECONDS;

	uint32_t h = ((uint32_t)u->o.index + 1) * 2654435761u ^ ((uint32_t)days + 1) * 2246822519u;
	h ^= h >> 15;
	h *= 2654435761u;
	h ^= h >> 13;

	const float off = dawn * (0.25f + 0.60f * (h & 0xFF) / 255.0f);
	const float on = dusk + (PHASE_NIGHT_BEGIN - PHASE_DUSK_BEGIN) * (0.20f + 0.65f * ((h >> 8) & 0xFF) / 255.0f);

	return (p < 0.5f * dusk) ? 1.0f - DN_Clamp01((p - off) / fade) : DN_Clamp01((p - on) / fade);
}

/* The muzzle flashes of the last few shots, wherever they were. */
#define MAX_FLASHES 64
#define FLASH_TICKS 16

static struct {
	tile32 position;
	int64_t start;
	bool big;
} s_flashes[MAX_FLASHES];

static int s_nextFlash;

void
DayNight_NoteMuzzleFlash(tile32 position, bool big)
{
	if (!g_replicaMode)
		return;

	s_flashes[s_nextFlash].position = position;
	s_flashes[s_nextFlash].start = g_timerGame;
	s_flashes[s_nextFlash].big = big;
	s_nextFlash = (s_nextFlash + 1) % MAX_FLASHES;
}

/* Full at once, then quickly gone. */
static void
DN_AddMuzzleFlashes(void)
{
	for (int i = 0; i < MAX_FLASHES; i++) {
		const int64_t age = g_timerGame - s_flashes[i].start;
		int x, y;

		if (s_flashes[i].start <= g_tickScenarioStart || age < 0 || age >= FLASH_TICKS)
			continue;

		if (DN_IsHidden(s_flashes[i].position) || !Map_IsPositionInViewport(s_flashes[i].position, &x, &y))
			continue;

		const int before = s_numLights;

		DN_AddLight(x, y, 0.0f, 0.0f, 0, LIGHT_MUZZLE);
		if (s_numLights > before) {
			const float t = (float)age / FLASH_TICKS;

			s_lights[before].strength = 1.0f - t * t;
			s_lights[before].range = s_flashes[i].big ? 1.0f : 0.65f;
		}
	}
}

static void
DN_GatherLights(void)
{
	PoolFindStruct find;

	s_numLights = 0;

	DN_UpdatePower();

	for (const Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
			u != NULL;
			u = Unit_FindNext(&find)) {
		const UnitInfo *ui = &g_table_unitInfo[u->o.type];

		if (u->o.flags.s.isNotOnMap || u->o.type == UNIT_SANDWORM || DN_IsHidden(u->o.position))
			continue;

		int x, y;
		if (!Map_IsPositionInViewport(u->o.position, &x, &y))
			continue;

		const int first = s_numLights;
		const bool lamps = (ui->movementType != MOVEMENT_WINGER)
			|| (g_replicaMode && (u->o.type == UNIT_CARRYALL || u->o.type == UNIT_ORNITHOPTER));
		const float strength = lamps ? DN_UnitLight(u) : 1.0f;

		if (strength <= 0.0f)
			continue;

		if (ui->movementType == MOVEMENT_FOOT) {
			/* A flashlight, pointing the way the soldier faces.  A squad has one wide light between them. */
			const float a = (float)(uint8)u->orientation[0].current * 2.0f * PI_F / 256.0f;

			const bool squad = (u->o.type == UNIT_INFANTRY || u->o.type == UNIT_TROOPERS);

			DN_AddLight(x, y, sinf(a), -cosf(a), 0, squad ? LIGHT_SQUAD : LIGHT_FOOT);
		} else if (lamps && ui->movementType == MOVEMENT_WINGER) {
			/* A spotlight on the ground ahead, and floodlights on what is below. */
			const float a = (float)(uint8)Shape_SmoothOrientation(&u->orientation[0]) * 2.0f * PI_F / 256.0f;

			DN_AddLight(x, y, sinf(a), -cosf(a), 0, LIGHT_AIRCRAFT);
		} else if (ui->movementType == MOVEMENT_WINGER) {
			/* The others carry no light, but the tax frigate's thrusters glow. */
			const float thrust = Tithe_GetThrust(u);

			if (thrust > 0.0f) {
				DN_AddLight(x, y, 0.0f, 0.0f, 0, LIGHT_THRUSTERS);
				if (s_numLights > 0 && s_lights[s_numLights - 1].kind == LIGHT_THRUSTERS)
					s_lights[s_numLights - 1].strength = thrust;
			}
		} else {
			/* Where the hull faces, not the turret: 0 is up, and it turns clockwise. */
			const float a = (float)(uint8)Shape_SmoothOrientation(&u->orientation[0]) * 2.0f * PI_F / 256.0f;

			DN_AddLight(x, y, sinf(a), -cosf(a), 0, LIGHT_HEADLIGHT);
		}

		if (lamps && s_numLights > first)
			s_lights[first].strength = strength;

		if (DayNight_RadarHelpsLights(Unit_GetHouseID(u))) {
			for (int i = first; i < s_numLights; i++)
				s_lights[i].range = RADAR_LIGHT_RANGE;
		}
	}

	for (const Structure *s = Structure_FindFirst(&find, HOUSE_INVALID, STRUCTURE_INVALID);
			s != NULL;
			s = Structure_FindNext(&find)) {
		if (s->o.flags.s.isNotOnMap || !DN_IsSolidStructure(s->o.type) || DN_IsHidden(s->o.position))
			continue;

		/* Without enough power the lights go out, and come back on bit by bit. */
		const float strength = DN_BuildingLight(s);

		if (strength <= 0.0f)
			continue;

		int x, y;
		if (!Map_IsPositionInViewport(s->o.position, &x, &y))
			continue;

		const XYSize *size = &g_table_structure_layoutSize[g_table_structureInfo[s->o.type].layout];

		DN_AddLight(x + size->width * 8, y + size->height * 8, 0.0f, 0.0f,
				(size->width > size->height) ? size->width : size->height, LIGHT_BUILDING);

		if (s_numLights > 0 && s_lights[s_numLights - 1].kind == LIGHT_BUILDING)
			s_lights[s_numLights - 1].strength = strength;
	}

	for (int i = 1; i < Explosion_Get_NumActive(); i++) {
		const Explosion *e = Explosion_Get_ByIndex(i);
		int x, y;

		if (e->spriteID == 0 || DN_IsHidden(e->position) || !Map_IsPositionInViewport(e->position, &x, &y))
			continue;

		DN_AddLight(x, y, 0.0f, 0.0f, 0, LIGHT_EXPLOSION);
	}

	DN_AddMuzzleFlashes();
}

/* The gentle edge of a light is so faint that it may reach a little further. */
#define LIGHT_EDGE 1.1f

/* How strong a light is, t of the way in from its edge: it starts and ends gently, so that no edge shows. */
static float
DN_Falloff(float t)
{
	return DN_Smooth(t);
}

/* A soft light: the full amount at the middle, fading out to nothing at the edge. */
static void
DN_SoftLight(int cx, int cy, float radius, float amount, float darkness)
{
	enum { RINGS = 12, POINTS = 48 };
	float xy[RINGS * POINTS][2], alpha[RINGS];

	radius *= LIGHT_EDGE;

	for (int i = 0; i < RINGS; i++) {
		const float t = (float)i / RINGS;

		alpha[i] = darkness * amount * DN_Falloff(t);

		for (int s = 0; s < POINTS; s++) {
			const float a = 2.0f * PI_F * s / POINTS;

			xy[i * POINTS + s][0] = cx + radius * (1.0f - t) * cosf(a);
			xy[i * POINTS + s][1] = cy + radius * (1.0f - t) * sinf(a);
		}
	}

	Prim_FillGradient_RGBA(xy, alpha, RINGS, POINTS, (float)cx, (float)cy, darkness * amount, 0, 0, 0);
}

/* A beam of light: it starts as wide as the unit, at its front, and spreads from there, with
 * half the angle to each side of the direction dx,dy.  It is brightest along the middle, and
 * fades out to the left and the right all the way, as well as towards the far end.  The bright
 * part is wide, or the beam would seem to have a thin one inside it.  It also fades in, over
 * the distance soft before its front.
 */
static void
DN_Beam(float cx, float cy, float dx, float dy, float front, float soft, float halfWidth, float length, float halfAngle, float amount, float darkness)
{
	enum { ROWS = 12, COLS = 17 };
	float xy[ROWS * COLS][2], alpha[ROWS * COLS];

	cx += dx * front;
	cy += dy * front;
	length *= LIGHT_EDGE;
	halfWidth *= 1.4f;
	halfAngle *= 1.35f;     /* The outer part is so faint that the beam looks as wide as it was. */

	for (int i = 0; i < ROWS; i++) {
		/* The first two rows are behind the front, the others go out to the far end. */
		const float v = (float)(i - 2) / (ROWS - 3);
		const float strength = (i < 2) ? 0.5f * i : DN_Falloff(1.0f - v);

		for (int s = 0; s < COLS; s++) {
			const float u = 2.0f * (float)s / (COLS - 1) - 1.0f;
			const float round = sqrtf(1.0f - u * u);
			const float along = (i < 2) ? -soft * round * (1.0f - 0.5f * i) : cosf(halfAngle * u) * length * v;
			const float across = halfWidth * u + ((i < 2) ? 0.0f : sinf(halfAngle * u) * length * v);

			xy[i * COLS + s][0] = cx + dx * along - dy * across;
			xy[i * COLS + s][1] = cy + dy * along + dx * across;
			alpha[i * COLS + s] = darkness * amount * strength * DN_Falloff((1.0f - fabsf(u)) / 0.75f);
		}
	}

	Prim_FillMesh_RGBA(xy, alpha, ROWS, COLS, 0, 0, 0);
}

/* Units see three times as far as they used to, and the light is much stronger. */
#define UNIT_LIGHT_RANGE 3.0f

/* How wide the lights are, beams and round ones alike. */
#define LIGHT_WIDTH 1.2f

/* The lights make holes in the darkness.  Where they overlap, they simply blend. */
static void
DN_PaintLight(const Light *l, float darkness)
{
	const int cx = l->x, cy = l->y;
	const float R = UNIT_LIGHT_RANGE * l->range, W = LIGHT_WIDTH;

	switch (l->kind) {
		case LIGHT_HEADLIGHT:
			/* A beam in front of the vehicle, as wide as it is, with no circle round it. */
			DN_Beam((float)cx, (float)cy, l->dx, l->dy, 5.0f, 7.0f, 6.0f * W, 31.0f * R - 5.0f, 0.62f * W, 0.85f * l->strength, darkness);
			break;

		case LIGHT_FOOT:
			/* One soldier's flashlight: shorter, and wide as well. */
			DN_Beam((float)cx, (float)cy, l->dx, l->dy, 1.0f, 4.0f, 2.0f * W, 17.0f * R, 0.60f * W, 0.80f * l->strength, darkness);
			break;

		case LIGHT_SQUAD:
			/* One light as wide as the squad, 30% wider and longer than that of one soldier. */
			DN_Beam((float)cx, (float)cy, l->dx, l->dy, 5.0f, 14.0f, 7.8f * W, 22.1f * R - 4.0f, 0.88f * W, 0.80f * l->strength, darkness);
			break;

		case LIGHT_AIRCRAFT:
			/* Floodlights all round it, and a wide spotlight, which is brightest where it meets the ground. */
			DN_SoftLight(cx, cy, 66.0f * W, 0.80f * l->strength, darkness);
			DN_Beam((float)cx, (float)cy, l->dx, l->dy, 4.0f, 8.0f, 7.0f * W, 36.0f * R, 0.45f * W, 0.60f * l->strength, darkness);
			DN_SoftLight((int)(cx + l->dx * 20.0f * R), (int)(cy + l->dy * 20.0f * R), 36.0f * W, 0.65f * l->strength, darkness);
			break;

		case LIGHT_THRUSTERS:
			DN_SoftLight(cx, cy, 34.0f * W, 0.18f * l->strength, darkness);
			break;

		case LIGHT_BUILDING:
			/* Large: a building lights up a wide area, three times what it did. */
			DN_SoftLight(cx, cy, (30.0f + 14.0f * l->size) * 3.0f * W, 0.90f * l->strength, darkness);
			DN_SoftLight(cx, cy, (14.0f + 7.0f * l->size) * 3.0f * W, 0.60f * l->strength, darkness);
			break;

		case LIGHT_EXPLOSION:
			DN_SoftLight(cx, cy, 28.0f * W, 0.75f, darkness);
			DN_SoftLight(cx, cy, 14.0f * W, 0.55f, darkness);
			break;

		case LIGHT_MUZZLE:
			DN_SoftLight(cx, cy, 44.0f * l->range, 0.85f * l->strength, darkness);
			DN_SoftLight(cx, cy, 20.0f * l->range, 0.60f * l->strength, darkness);
			break;
	}
}

/* How much of a tile is sand, 0 to 1, going by what the player has seen of it.  Negative: not seen. */
static float
DN_Sandiness(int tx, int ty)
{
	if (tx < 0 || ty < 0 || tx >= MAP_SIZE_MAX || ty >= MAP_SIZE_MAX)
		return -1.0f;

	const uint16 packed = Tile_PackXY(tx, ty);

	if (!Map_IsUnveiledToHouse(g_playerHouseID, packed))
		return -1.0f;

	switch (Map_GetLandscapeTypeVisible(packed)) {
		case LST_NORMAL_SAND:
		case LST_ENTIRELY_DUNE:
		case LST_PARTIAL_DUNE:
		case LST_BLOOM_FIELD:
			return 1.0f;

		/* With the detailed terrain the rock on it is coloured by itself. */
		case LST_PARTIAL_ROCK:
			return g_detailed_terrain ? 1.0f : 0.8f;

		case LST_MOSTLY_ROCK:
			return g_detailed_terrain ? 1.0f : 0.5f;

		/* Less, so that it still stands out. */
		case LST_SPICE:
		case LST_THICK_SPICE:
			return 0.6f;

		default:
			return 0.0f;
	}
}

/* The dark is bluer over sand, and a little warmer over the grey of the rock, so that both
 * end up the same blue, the rock only darker.  This only colours the darkness layer, so where
 * a light takes the darkness away the blue goes with it.  It is blended from tile to tile, so
 * that the edges are not blocky.  Ground that was never seen keeps the plain dark, r,g,b.
 */
static void
DN_TintGround(int w, int h, float night, unsigned char r, unsigned char g, unsigned char b)
{
	enum { MAX_COLS = 160, MAX_ROWS = 100 };
	static float unseen[(MAX_COLS + 1) * (MAX_ROWS + 1)];
	static float sand[(MAX_COLS + 1) * (MAX_ROWS + 1)];

	const int x0 = Tile_GetPackedX(g_viewportPosition);
	const int y0 = Tile_GetPackedY(g_viewportPosition);
	const int cols = (w + g_viewport_scrollOffsetX + TILE_SIZE - 1) / TILE_SIZE;
	const int rows = (h + g_viewport_scrollOffsetY + TILE_SIZE - 1) / TILE_SIZE;

	if (cols > MAX_COLS || rows > MAX_ROWS)
		return;

	for (int j = 0; j <= rows; j++) {
		for (int i = 0; i <= cols; i++) {
			float hidden = 0.0f, sandy = 0.0f;

			for (int k = 0; k < 4; k++) {
				const float s = DN_Sandiness(x0 + i - (k & 1), y0 + j - (k >> 1));

				if (s < 0.0f)
					hidden += 0.25f;
				else
					sandy += 0.25f * s;
			}

			unseen[j * (cols + 1) + i] = hidden;
			sand[j * (cols + 1) + i] = night * sandy;
		}
	}

	/* The layer clips it, so the box is only there to be large enough. */
	const float x = (float)-g_viewport_scrollOffsetX, y = (float)-g_viewport_scrollOffsetY;
	const float edge = (float)TILE_SIZE;

	Prim_SetBlend(PRIM_BLEND_TINT);
	Prim_FillRect_RGBA(0, 0, w, h, 10, 17, 54, (unsigned char)(255.0f * night));
	Prim_AlphaGrid(cols, rows, sand, x, y, edge, 0, 20, 76, -edge, -edge, w + edge, h + edge);
	Terrain_DrawRockMask((int)x - TILE_SIZE * x0, (int)y - TILE_SIZE * y0, 10, 17, 54, (unsigned char)(255.0f * night));
	Prim_AlphaGrid(cols, rows, unseen, x, y, edge, r, g, b, -edge, -edge, w + edge, h + edge);
}

/* The fire at the muzzle colours the ground that it lights. */
static void
DN_DrawMuzzleGlow(int ox, int oy, float night)
{
	Prim_SetAdditive(true);

	for (int i = 0; i < s_numLights; i++) {
		const Light *l = &s_lights[i];

		if (l->kind != LIGHT_MUZZLE)
			continue;

		enum { POINTS = 32 };
		const float cx = (float)(ox + l->x), cy = (float)(oy + l->y);
		const float none = 0.0f;
		float xy[POINTS][2];

		for (int s = 0; s < POINTS; s++) {
			xy[s][0] = cx + 29.0f * l->range * cosf(2.0f * PI_F * s / POINTS);
			xy[s][1] = cy + 29.0f * l->range * sinf(2.0f * PI_F * s / POINTS);
		}

		Prim_FillGradient_RGBA(xy, &none, 1, POINTS, cx, cy, 72.0f * l->strength * night, 255, 150, 50);
	}

	Prim_SetAdditive(false);
}

/* One lit mark on a landing pad, w pixels wide: the light itself, and its glow on what is round it. */
static void
DN_PadGlow(float cx, float cy, float w, const unsigned char *c, float strength)
{
	const int num = (w > 0.0f) ? 5 : 1;

	for (int i = 0; i < num; i++) {
		const float x = (num > 1) ? cx - w / 2 + w * i / (num - 1) : cx;

		for (int k = 1; k <= 8; k++) {
			Prim_FillCircle_RGBA(x, cy, 0.9f * LIGHT_WIDTH * k, c[0], c[1], c[2],
					(unsigned char)(((num > 1) ? 6.0f : 14.5f) * strength));
		}
	}
}

/* The marks on the landing pad of a refinery light up in turn, in the colour of the house, while
 * a harvester is on its way.  In the dark those that are lit glow.
 */
static void
DN_DrawPadLights(int ox, int oy, float night)
{
	const uint16 *icons = &g_iconMap[g_iconMap[ICM_ICONGROUP_SPICE_REFINERY]];
	PoolFindStruct find;

	Prim_SetAdditive(true);

	for (const Structure *s = Structure_FindFirst(&find, HOUSE_INVALID, STRUCTURE_REFINERY);
			s != NULL;
			s = Structure_FindNext(&find)) {
		if (s->state != STRUCTURE_STATE_BUSY || s->o.flags.s.isNotOnMap || DN_IsHidden(s->o.position))
			continue;

		const float strength = night * DN_BuildingLight(s);
		int x, y;

		if (strength <= 0.0f || !Map_IsPositionInViewport(s->o.position, &x, &y))
			continue;

		/* As set by its animation: six tiles for each picture, and the pad is the right hand column. */
		const uint16 icon = g_map[Tile_PackTile(s->o.position) + 2].groundSpriteID;
		const float cx = ox + x + 40.0f, cy = oy + y + 16.0f;
		unsigned char ramp[7][3];

		VideoA5_GetHouseRamp(s->o.houseID, ramp);

		if (icon == icons[6 * 2 + 2]) {
			DN_PadGlow(cx, cy - 12.5f, 8.0f, ramp[1], strength);
			DN_PadGlow(cx, cy + 12.5f, 8.0f, ramp[1], strength);
		} else if (icon == icons[6 * 4 + 2]) {
			DN_PadGlow(cx, cy - 7.7f, 5.0f, ramp[1], strength);
			DN_PadGlow(cx, cy + 7.7f, 5.0f, ramp[1], strength);
		} else if (icon == icons[6 * 6 + 2]) {
			DN_PadGlow(cx, cy, 0.0f, ramp[1], strength);
		}
	}

	Prim_SetAdditive(false);
}

void
DayNight_DrawDarkness(void)
{
	static int64_t s_testStart = 0;
	static bool s_testShot = false;

	if (g_debugTestDayNight) {
		const int64_t wall = Timer_GetTicks();

		if (s_testStart == 0)
			s_testStart = wall;

		if (!s_testShot && wall - s_testStart > 3 * TICKS_PER_SECOND) {
			s_testShot = true;
			VideoA5_CaptureScreenshot();
		}

		if (s_testShot && wall - s_testStart > 5 * TICKS_PER_SECOND)
			exit(0);
	}

	if (!g_day_night)
		return;

	const float n = 1.0f - DayNight_Daylight();
	if (n < 0.02f)
		return;

	int w, h, ox, oy;
	DN_Viewport(&w, &h, &ox, &oy);

	/* The ambient colour: a warm brown in the twilight, a deep blue at night. */
	const float k = DN_Clamp01(powf(n, 0.8f));
	const unsigned char r = (unsigned char)(66.0f + (6.0f - 66.0f) * k);
	const unsigned char g = (unsigned char)(30.0f + (12.0f - 30.0f) * k);
	const unsigned char b = (unsigned char)(24.0f + (44.0f - 24.0f) * k);
	const int darkness = (int)(255.0f * 0.76f * powf(n, 1.1f));

	DN_GatherLights();

	/* Ground that is hidden is black, which would show up as black patches where
	 * the lights are.  At night it is the colour of the dark instead.
	 */
	for (int ty = 0; ty < MAP_SIZE_MAX && !Fog_Active(); ty++) {   /* The hardware fog is the colour of the dark already. */
		for (int tx = 0; tx < MAP_SIZE_MAX; tx++) {
			const tile32 corner = { (uint16)(tx * 256), (uint16)(ty * 256) };
			int x, y;

			if (!Map_IsPositionInViewport(corner, &x, &y))
				continue;

			if (g_mapVisible[Tile_PackXY(tx, ty)].fogOverlayBits != 0xF)
				continue;

			Prim_FillRect_RGBA(ox + x, oy + y, ox + x + 16, oy + y + 16,
					6, 10, 34, (unsigned char)(255.0f * DN_Clamp01(n * 1.3f)));
		}
	}

	if (!Prim_LayerBegin(PRIM_LAYER_DARK, w, h, r, g, b, (unsigned char)darkness))
		return;

	DN_TintGround(w, h, n * n, r, g, b);   /* Late in the dusk, after the brown of the twilight. */

	/* Each light takes some of the darkness away.  Where they overlap, they blend into one. */
	Prim_SetBlend(PRIM_BLEND_PUNCH);
	for (int i = 0; i < s_numLights; i++)
		DN_PaintLight(&s_lights[i], (float)darkness);

	Prim_LayerEnd();
	Prim_LayerDraw(PRIM_LAYER_DARK, ox, oy);
	DN_DrawPadLights(ox, oy, n);
	DN_DrawMuzzleGlow(ox, oy, n);
}

/*--------------------------------------------------------------*/


/* The time of day, as a dial in the top right corner of the map.  Noon is at the
 * top and midnight at the bottom, and the pointer goes round clockwise.
 */

static float
DN_ClockRadius(void)
{
	return floorf(18.0f * g_screenDiv[SCREENDIV_SIDEBAR].scalex);
}

int
DayNight_ClockWidth(void)
{
	return g_day_night ? (int)(2.0f * DN_ClockRadius() + 3.0f * g_screenDiv[SCREENDIV_SIDEBAR].scalex) : 0;
}

/* 0 is up, 0.25 is right. */
static void
DN_ClockPoint(float cx, float cy, float r, float turn, float *x, float *y)
{
	*x = cx + r * sinf(2.0f * PI_F * turn);
	*y = cy - r * cosf(2.0f * PI_F * turn);
}

/* A line from the middle outwards, from r1 to r2. */
static void
DN_ClockMark(float cx, float cy, float r1, float r2, float turn, float width, unsigned char r, unsigned char g, unsigned char b, unsigned char alpha)
{
	const float dx = 0.5f * width * cosf(2.0f * PI_F * turn);
	const float dy = 0.5f * width * sinf(2.0f * PI_F * turn);
	float x1, y1, x2, y2;

	DN_ClockPoint(cx, cy, r1, turn, &x1, &y1);
	DN_ClockPoint(cx, cy, r2, turn, &x2, &y2);
	Prim_FillTriangle_RGBA(x1 - dx, y1 - dy, x1 + dx, y1 + dy, x2 + dx, y2 + dy, r, g, b, alpha);
	Prim_FillTriangle_RGBA(x1 - dx, y1 - dy, x2 + dx, y2 + dy, x2 - dx, y2 - dy, r, g, b, alpha);
}

static void
DN_ClockPointer(float cx, float cy, float r1, float r2, float turn, float width, unsigned char r, unsigned char g, unsigned char b)
{
	const float dx = 0.5f * width * cosf(2.0f * PI_F * turn);
	const float dy = 0.5f * width * sinf(2.0f * PI_F * turn);
	float x1, y1, x2, y2;

	DN_ClockPoint(cx, cy, r1, turn, &x1, &y1);
	DN_ClockPoint(cx, cy, r2, turn, &x2, &y2);
	Prim_FillTriangle_RGBA(x1 - dx, y1 - dy, x1 + dx, y1 + dy, x2, y2, r, g, b, 255);
}

void
DayNight_DrawClock(void)
{
	enum { SEGMENTS = 96 };

	/* Noon is halfway through the day. */
	const float noon = 0.5f * (PHASE_DAY_BEGIN + PHASE_DUSK_BEGIN);

	if (!g_day_night)
		return;

	const enum ScreenDivID old_div = A5_SaveTransform();
	const ScreenDiv *viewport = &g_screenDiv[SCREENDIV_VIEWPORT];
	const ScreenDiv *sidebar = &g_screenDiv[SCREENDIV_SIDEBAR];
	const float unit = sidebar->scalex;
	const float rad = DN_ClockRadius();
	const float cx = sidebar->x - rad - 1.5f * unit;
	const float cy = viewport->y + rad + 1.5f * unit;
	const float p = DayNight_Phase();
	const float now = p - noon;

	/* In pixels, so that it is round. */
	A5_UseTransform(SCREENDIV_MAIN);

	/* The rim, in the gold of the interface. */
	Prim_FillCircle_RGBA(cx, cy, rad, 24, 14, 0, 230);
	Prim_FillCircle_RGBA(cx, cy, rad - 0.5f * unit, 124, 80, 0, 255);
	Prim_FillCircle_RGBA(cx, cy, rad - 1.0f * unit, 252, 208, 124, 255);
	Prim_FillCircle_RGBA(cx, cy, rad - 1.5f * unit, 180, 124, 12, 255);
	Prim_FillCircle_RGBA(cx, cy, rad - 3.0f * unit, 124, 80, 0, 255);
	Prim_FillCircle_RGBA(cx, cy, rad - 3.5f * unit, 32, 20, 4, 255);

	/* Day, dusk, night and dawn. */
	const float outer = rad - 4.0f * unit;
	const float inner = 5.0f * unit;
	unsigned char colour[SEGMENTS][3];

	for (int i = 0; i < SEGMENTS; i++) {
		static const float day[3] = { 214, 178, 112 }, night[3] = { 34, 58, 122 }, twilight[3] = { 206, 98, 52 };
		const float d = DN_DaylightAt(fmodf(noon + (i + 0.5f) / SEGMENTS, 1.0f));

		for (int c = 0; c < 3; c++) {
			colour[i][c] = (d >= 0.5f)
				? twilight[c] + (day[c] - twilight[c]) * (d - 0.5f) * 2.0f
				: night[c] + (twilight[c] - night[c]) * d * 2.0f;
		}
	}

	Prim_FillRing_RGB(cx, cy, inner, outer, colour, SEGMENTS);

	for (int i = 0; i < 12; i++) {
		const bool quarter = (i % 3 == 0);

		DN_ClockMark(cx, cy, outer - (quarter ? 3.5f : 2.0f) * unit, outer, i / 12.0f, quarter ? 0.75f * unit : 0.5f * unit, 32, 20, 4, 200);
	}

	/* Purple: when the Sardaukar come for the spice tax, over the next full day. */
	const int64_t cycle = (int64_t)TICKS_PER_SECOND * DAYNIGHT_CYCLE_SECONDS;
	int64_t when[4];
	bool visiting = false;
	const int pickups = Tithe_GetPickups(when, 4, cycle, &visiting);

	for (int i = 0; i < pickups; i++) {
		const float turn = now + (float)(when[i] - g_timerGame) / (float)cycle;

		DN_ClockMark(cx, cy, outer - 4.0f * unit, rad - 0.5f * unit, turn, 2.0f * unit, 32, 8, 44, 255);
		DN_ClockMark(cx, cy, outer - 3.5f * unit, rad - 1.0f * unit, turn, 1.0f * unit, 206, 92, 250, 255);
	}

	/* The frigate is here now. */
	if (visiting)
		Prim_Circle_RGBA(cx, cy, rad - 2.25f * unit, 206, 92, 250, 255, 1.5f * unit);

	/* Where we are. */
	DN_ClockPointer(cx, cy, 2.0f * unit, outer + 0.5f * unit, now, 5.5f * unit, 32, 20, 4);
	DN_ClockPointer(cx, cy, 2.0f * unit, outer - 1.0f * unit, now, 3.5f * unit, 255, 244, 214);

	/* The sun or the moon in the middle. */
	Prim_FillCircle_RGBA(cx, cy, inner + 0.5f * unit, 124, 80, 0, 255);
	Prim_FillCircle_RGBA(cx, cy, inner, 32, 20, 4, 255);

	if (DayNight_Daylight() >= 0.5f) {
		for (int i = 0; i < 8; i++)
			DN_ClockPointer(cx, cy, 2.0f * unit, 4.5f * unit, i / 8.0f, 1.5f * unit, 255, 170, 40);

		Prim_FillCircle_RGBA(cx, cy, 2.5f * unit, 255, 214, 70, 255);
	} else {
		Prim_FillCircle_RGBA(cx, cy, 3.5f * unit, 206, 216, 250, 255);
		Prim_FillCircle_RGBA(cx + 1.6f * unit, cy - 0.8f * unit, 3.0f * unit, 32, 20, 4, 255);
	}

	A5_UseTransform(old_div);
}
