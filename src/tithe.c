/** @file src/tithe.c The Sardaukar tithe.
 *
 * Twice a day a Sardaukar frigate comes in for the spice tax.  It lands on one of
 * the player's refineries, takes the money there and leaves.  While they are all
 * busy, or the money is not there, it hovers near one for up to two minutes, so
 * that it never keeps a harvester out for nothing.  When it has the money, it
 * leaves.  When there is none, the frigate leaves empty-handed, and after three of
 * those in a row the Sardaukar send reinforcements to wipe out the player:
 * three devastators and three sets of troopers, each brought in by carryall.
 *
 * The timer for the next pickup is shown in the top bar.
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "tithe.h"

#include "daynight.h"

#include "gui/gui.h"
#include "house.h"
#include "map.h"
#include "net/net.h"
#include "object.h"
#include "opendune.h"
#include "replicamode.h"
#include "pool/pool.h"
#include "pool/pool_house.h"
#include "pool/pool_structure.h"
#include "pool/pool_unit.h"
#include "scenario.h"
#include "structure.h"
#include "timer/timer.h"
#include "tools/coord.h"
#include "tools/encoded_index.h"
#include "tools/random_general.h"
#include "tools/random_lcg.h"
#include "unit.h"

bool g_tithe = true;
bool g_debugTestTithe = false;

#define TICKS_PER_SECOND 60

#define TITHE_CREDITS (s_credits)
#define TITHE_CREDITS_FIRST 50      /* The first mission. */
#define TITHE_CREDITS_MAX 300       /* The eighth: the last that has a tax. */

/* The tax grows with the campaign: 50 credits in the first mission, up to 300 in
 * the eighth, in steps of ten.  (The ninth has none: see Tithe_Enabled.)
 */
static int
Tithe_Credits(void)
{
	const int mission = (g_campaignID > 7) ? 7 : g_campaignID;     /* 0 to 7 */
	const int credits = TITHE_CREDITS_FIRST + (TITHE_CREDITS_MAX - TITHE_CREDITS_FIRST) * mission / 7;

	return (credits + 5) / 10 * 10;
}
#define TITHE_LAST_CAMPAIGN_ID 8   /* g_campaignID counts the missions won: 8 while playing the ninth. */
#define TITHE_MAX_MISSES 3
#define TITHE_HOUSE HOUSE_SARDAUKAR

/* Two tithes in each day and night, 40% of it apart: half a day in, and 40% of a day
 * after that, with two minutes of waiting.  The test is much quicker: every 40
 * seconds from 10 seconds in.
 */
#define PICKUP_FIRST 0.5            /* Of a day and night, from the start of each. */
#define PICKUP_APART 0.4
#define WAIT_SECONDS (g_debugTestTithe ? 15 : 120)

/* Each tithe is 80% to 120% of Tithe_Credits(). */
#define CREDITS_VARY_PERCENT 20

enum TitheState {
	TITHE_IDLE,         /* Waiting for the next pickup. */
	TITHE_INBOUND,      /* The frigate is on its way to the refinery, or to where it waits. */
	TITHE_WAITING,      /* It hovers near a refinery, for one to be free and for the money. */
	TITHE_LANDED,       /* It is down on the refinery, taking the money. */
	TITHE_LEAVING       /* It has what it came for, or has given up. */
};

#define NUM_PUNISHMENT 6

#define COLLECT_SECONDS 5           /* On the refinery. */
#define APPROACH_DISTANCE (6 * 256) /* From here on it needs the refinery to itself. */
#define LANDING_DISTANCE 1024       /* From here on it flies slowly, on its thrusters. */

static enum TitheState s_state = TITHE_IDLE;
static int64_t s_scenarioStart = -1;
static int64_t s_scheduleBase = 0;      /* Game time the pickups are counted from. */
static int s_pickup = 0;                /* Which pickup is next, counting from 0. */
static int64_t s_nextArrival = 0;       /* Game time of the next pickup. */
static int s_credits = 0;               /* What the next (or this) tithe is. */
static int64_t s_nextTry = 0;           /* When to try again to launch the frigate. */
static int64_t s_leaveAt = 0;           /* Game time when the frigate gives up waiting. */
static int64_t s_nextStep = 0;
static int64_t s_nextPending = 0;
static int64_t s_testStart = 0;
static int s_misses = 0;
static uint16 s_frigateIndex = UNIT_INDEX_INVALID;
static uint16 s_refineryIndex = STRUCTURE_INDEX_INVALID;
static enum UnitType s_pending[NUM_PUNISHMENT];
static int s_numPending = 0;
static int s_punishments = 0;
static int s_visits = 0;

static bool s_waits = false;            /* It has found no refinery free, or no money: it goes to s_waitTarget. */
static tile32 s_waitTarget;
static bool s_turning = false;          /* Has a refinery, and turns towards it before it moves off. */
static bool s_lined = false;            /* Right above the pad, and coming down to it. */
static int64_t s_collectAt = 0;         /* Game time when it has the money on board. */

static void
Tithe_Log(const char *fmt, ...)
{
	if (!g_debugTestTithe)
		return;

	FILE *log = fopen("tithe_test.log", "a");
	if (log == NULL)
		return;

	va_list ap;

	fprintf(log, "t=%ds ", (int)((g_timerGame - s_testStart) / TICKS_PER_SECOND));
	va_start(ap, fmt);
	vfprintf(log, fmt, ap);
	va_end(ap);
	fputc('\n', log);
	fclose(log);
}

static bool
Tithe_Enabled(void)
{
	if (!g_replicaMode || (!g_tithe && !g_debugTestTithe))
		return false;

	/* The money and the frigate are the server's to take and make: single player only. */
	if (g_host_type != HOSTTYPE_NONE)
		return false;

	if (g_playerHouseID == TITHE_HOUSE || g_playerHouseID >= HOUSE_NEUTRAL)
		return false;

	if (House_IsHuman(TITHE_HOUSE) || House_AreAllied(TITHE_HOUSE, g_playerHouseID))
		return false;

	/* In the last mission the Emperor is at war with the player: no tax. */
	if (g_campaign_selected == CAMPAIGNID_DUNE_II && g_campaignID == TITHE_LAST_CAMPAIGN_ID)
		return false;

	return true;
}

static Unit *
Tithe_GetFrigate(void)
{
	if (s_frigateIndex == UNIT_INDEX_INVALID)
		return NULL;

	Unit *u = Unit_Get_ByIndex(s_frigateIndex);

	if (!u->o.flags.s.used || u->o.type != UNIT_FRIGATE || u->o.houseID != TITHE_HOUSE)
		return NULL;

	return u;
}

bool
Tithe_ControlsUnit(const Unit *u)
{
	return s_state != TITHE_IDLE && s_frigateIndex != UNIT_INDEX_INVALID
		&& u->o.index == s_frigateIndex
		&& u->o.type == UNIT_FRIGATE && u->o.houseID == TITHE_HOUSE;
}

/*--------------------------------------------------------------*/

static tile32
Tithe_StructureCentre(const Structure *s)
{
	const XYSize *size = &g_table_structure_layoutSize[g_table_structureInfo[s->o.type].layout];
	tile32 t = s->o.position;

	t.x += size->width * 128;
	t.y += size->height * 128;
	return t;
}

/* The pad of a refinery is its right end, and harvesters park there facing down the screen. */
#define PAD_FACING ((int8)-128)
#define PAD_LINE_UP (4 * 256)

static tile32
Tithe_Pad(const Structure *s)
{
	tile32 t = s->o.position;

	t.x += 2 * 256 + 128;
	t.y += 256;
	return t;
}

/* Above the pad on the screen: from here the frigate comes straight down to it. */
static tile32
Tithe_LineUp(const Structure *s)
{
	const int top = g_mapInfos[g_scenario.mapScale].minY * 256 + 128;
	tile32 t = Tithe_Pad(s);

	if ((int)t.y - PAD_LINE_UP >= top)
		t.y -= PAD_LINE_UP;
	else if (t.y > top)
		t.y = top;
	return t;
}

/* Nothing inside, and nothing on its way there. */
static bool
Tithe_IsFree(const Structure *s)
{
	return s->state == STRUCTURE_STATE_IDLE && s->o.linkedID == 0xFF && s->o.script.variables[4] == 0;
}

/* The player's refinery nearest the middle of the map, of the free ones only if asked, or NULL. */
static Structure *
Tithe_FindRefinery(bool onlyFree)
{
	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];
	const int cx = mapInfo->minX + mapInfo->sizeX / 2;
	const int cy = mapInfo->minY + mapInfo->sizeY / 2;
	PoolFindStruct find;
	Structure *best = NULL;
	int bestScore = 0;

	for (Structure *s = Structure_FindFirst(&find, g_playerHouseID, STRUCTURE_REFINERY);
			s != NULL;
			s = Structure_FindNext(&find)) {
		if (s->o.flags.s.isNotOnMap || (onlyFree && !Tithe_IsFree(s)))
			continue;

		const uint16 packed = Tile_PackTile(s->o.position);
		const int dx = (int)Tile_GetPackedX(packed) - cx;
		const int dy = (int)Tile_GetPackedY(packed) - cy;
		const int score = dx * dx + dy * dy;

		if (best == NULL || score < bestScore) {
			best = s;
			bestScore = score;
		}
	}

	return best;
}

static House *
Tithe_GetHouse(void)
{
	House *h = House_Get_ByIndex(TITHE_HOUSE);

	/* The Sardaukar are not in every scenario: they join the game when they first come. */
	if (!h->flags.used) {
		h = House_Allocate(TITHE_HOUSE);

		if (h != NULL)
			h->unitCountMax = UNIT_MAX_PER_HOUSE_RAISED;
	}

	return h;
}

/*--------------------------------------------------------------*/

/*--------------------------------------------------------------*/

/* Ground with nothing on it. */
static bool
Tithe_IsOpenGround(int x, int y)
{
	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];

	if (x < mapInfo->minX + 1 || y < mapInfo->minY + 1
			|| x >= mapInfo->minX + mapInfo->sizeX - 1 || y >= mapInfo->minY + mapInfo->sizeY - 1)
		return false;

	const uint16 packed = Tile_PackXY(x, y);

	if (Object_GetByPackedTile(packed) != NULL)
		return false;

	switch (Map_GetLandscapeType(packed)) {
		case LST_NORMAL_SAND:
		case LST_PARTIAL_ROCK:
		case LST_ENTIRELY_DUNE:
		case LST_PARTIAL_DUNE:
		case LST_ENTIRELY_ROCK:
		case LST_MOSTLY_ROCK:
		case LST_SPICE:
		case LST_THICK_SPICE:
		case LST_CONCRETE_SLAB:
			return true;

		default:
			return false;
	}
}

/* Where the frigate waits: over open ground as near the refinery as there is, clear of the way in. */
static void
Tithe_PlanWaiting(const Unit *u, const Structure *refinery)
{
	const XYSize *size = &g_table_structure_layoutSize[g_table_structureInfo[refinery->o.type].layout];
	const uint16 corner = Tile_PackTile(refinery->o.position);
	const int rx0 = Tile_GetPackedX(corner), ry0 = Tile_GetPackedY(corner);
	const int rx1 = rx0 + size->width - 1, ry1 = ry0 + size->height - 1;
	const uint16 here = Tile_PackTile(u->o.position);
	const int ux = Tile_GetPackedX(here), uy = Tile_GetPackedY(here);
	int bestScore = -1;

	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];
	tile32 middle;

	middle.x = (mapInfo->minX + mapInfo->sizeX / 2) * 256;
	middle.y = (mapInfo->minY + mapInfo->sizeY / 2) * 256;

	/* With no such ground, just off the refinery, on the side of the middle of the map. */
	s_waitTarget = Tithe_StructureCentre(refinery);
	s_waitTarget = Tile_MoveByDirectionUnbounded(s_waitTarget, Tile_GetDirection(s_waitTarget, middle), 4 * 256);

	for (int y = ry0 - 8; y <= ry1 + 8; y++) {
		for (int x = rx0 - 8; x <= rx1 + 8; x++) {
			const int gapX = (x < rx0) ? rx0 - x : (x > rx1) ? x - rx1 : 0;
			const int gapY = (y < ry0) ? ry0 - y : (y > ry1) ? y - ry1 : 0;

			if (gapX < 3 && gapY < 3)
				continue;

			bool block = true;

			for (int k = 0; k < 9 && block; k++)
				block = Tithe_IsOpenGround(x + k % 3 - 1, y + k / 3 - 1);

			if (!block)
				continue;

			/* Of those as near, the one it reaches first. */
			const int score = (gapX > gapY ? gapX : gapY) * 10000 + (x - ux) * (x - ux) + (y - uy) * (y - uy);

			if (bestScore < 0 || score < bestScore) {
				s_waitTarget = Tile_Center(Tile_UnpackTile(Tile_PackXY(x, y)));
				bestScore = score;
			}
		}
	}

	s_waits = true;

	if (s_leaveAt == 0)
		s_leaveAt = g_timerGame + (int64_t)WAIT_SECONDS * TICKS_PER_SECOND;
}

/* The refinery is kept for the frigate as it is for a harvester on its way: they are linked. */
static bool
Tithe_Holds(const Unit *u, const Structure *s)
{
	return s->o.linkedID == 0xFF
		&& s->o.script.variables[4] == Tools_Index_Encode(u->o.index, IT_UNIT)
		&& u->o.script.variables[4] == Tools_Index_Encode(s->o.index, IT_STRUCTURE);
}

/* Takes a free refinery, or gives NULL. */
static Structure *
Tithe_Claim(Unit *u)
{
	Structure *s = Tithe_FindRefinery(true);

	if (s == NULL)
		return NULL;

	Object_Script_Variable4_Link(Tools_Index_Encode(u->o.index, IT_UNIT), Tools_Index_Encode(s->o.index, IT_STRUCTURE));

	if (!Tithe_Holds(u, s))
		return NULL;

	s_refineryIndex = s->o.index;
	s_lined = false;
	Tithe_Log("took refinery %d", (int)s->o.index);
	return s;
}

/* A free spot near the player's base for the reinforcements, or 0. */
static uint16
Tithe_FindDropTile(void)
{
	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];
	PoolFindStruct find;
	const Structure *anchor = Structure_FindFirst(&find, g_playerHouseID, STRUCTURE_CONSTRUCTION_YARD);

	if (anchor == NULL) {
		for (const Structure *s = Structure_FindFirst(&find, g_playerHouseID, STRUCTURE_INVALID);
				s != NULL;
				s = Structure_FindNext(&find)) {
			if (!Structure_SharesPoolElement(s->o.type) && !s->o.flags.s.isNotOnMap) {
				anchor = s;
				break;
			}
		}
	}

	if (anchor == NULL)
		return 0;

	const uint16 anchorPacked = Tile_PackTile(anchor->o.position);
	const int ax = Tile_GetPackedX(anchorPacked);
	const int ay = Tile_GetPackedY(anchorPacked);

	for (int attempt = 0; attempt < 60; attempt++) {
		const int radius = 3 + attempt / 10;
		const int x = ax + (int)Tools_RandomLCG_Range(0, 2 * radius) - radius;
		const int y = ay + (int)Tools_RandomLCG_Range(0, 2 * radius) - radius;

		if (x < mapInfo->minX + 1 || y < mapInfo->minY + 1
				|| x >= mapInfo->minX + mapInfo->sizeX - 1 || y >= mapInfo->minY + mapInfo->sizeY - 1)
			continue;

		const uint16 packed = Tile_PackXY(x, y);

		if (Object_GetByPackedTile(packed) != NULL)
			continue;

		switch (Map_GetLandscapeType(packed)) {
			case LST_NORMAL_SAND:
			case LST_PARTIAL_ROCK:
			case LST_ENTIRELY_DUNE:
			case LST_PARTIAL_DUNE:
			case LST_ENTIRELY_ROCK:
			case LST_MOSTLY_ROCK:
			case LST_SPICE:
			case LST_THICK_SPICE:
			case LST_CONCRETE_SLAB:
				return packed;

			default:
				break;
		}
	}

	return 0;
}

/* Three devastators and three sets of troopers, each in a carryall. */
static void
Tithe_Punish(void)
{
	s_punishments++;
	Tithe_GetHouse();

	for (int i = 0; i < 3; i++) {
		s_pending[i] = UNIT_DEVASTATOR;
		s_pending[3 + i] = UNIT_TROOPERS;
	}
	s_numPending = NUM_PUNISHMENT;
	s_nextPending = 0;

	GUI_DisplayText("The Sardaukar are sending reinforcements!", 3);
	Tithe_Log("punishment: %d units queued", s_numPending);
}

/* One delivery a second, as the carryalls and the drop spots are not always there. */
static void
Tithe_SendPending(void)
{
	if (s_numPending == 0 || g_timerGame < s_nextPending)
		return;

	s_nextPending = g_timerGame + TICKS_PER_SECOND;

	const uint16 packed = Tithe_FindDropTile();
	if (packed == 0)
		return;

	Unit *u = Unit_CreateWrapper(TITHE_HOUSE, s_pending[s_numPending - 1],
			Tools_Index_Encode(packed, IT_TILE));

	if (u == NULL)
		return;

	/* They are after the player, wherever they land. */
	u->o.seenByHouses = 0xFF;

	Tithe_Log("sent unit type %d to tile %d (%d left)", (int)u->o.type, (int)packed, s_numPending - 1);
	s_numPending--;
}

/*--------------------------------------------------------------*/

/* The game time of pickup k (0 the first). */
static int64_t
Tithe_PickupTime(int k)
{
	if (g_debugTestTithe)
		return s_scheduleBase + (int64_t)(10 + 40 * k) * TICKS_PER_SECOND;

	const int64_t day = (int64_t)DAYNIGHT_CYCLE_SECONDS * TICKS_PER_SECOND;

	return s_scheduleBase + day * (k / 2) + (int64_t)(day * (PICKUP_FIRST + (k % 2) * PICKUP_APART));
}

/* What the next tithe will be: within CREDITS_VARY_PERCENT of the usual, in fives. */
static void
Tithe_RollCredits(void)
{
	const int percent = 100 - CREDITS_VARY_PERCENT + Tools_Random_256() % (2 * CREDITS_VARY_PERCENT + 1);

	s_credits = (Tithe_Credits() * percent / 100 + 2) / 5 * 5;
}

static void
Tithe_Finish(void)
{
	s_state = TITHE_IDLE;
	s_frigateIndex = UNIT_INDEX_INVALID;
	s_refineryIndex = STRUCTURE_INDEX_INVALID;
	s_waits = false;
	s_turning = false;
	s_lined = false;
	s_leaveAt = 0;

	Tithe_RollCredits();
}

static void
Tithe_Reset(void)
{
	Unit *u = Tithe_GetFrigate();

	/* The frigate belongs to the old game. */
	if (u != NULL)
		Unit_Remove(u);

	Tithe_Finish();
	s_scenarioStart = g_tickScenarioStart;
	s_scheduleBase = g_debugTestTithe ? g_timerGame : g_tickScenarioStart;
	s_pickup = 0;
	while (Tithe_PickupTime(s_pickup) < g_timerGame)   /* A loaded game: those are past. */
		s_pickup++;
	s_nextArrival = Tithe_PickupTime(s_pickup);
	s_nextTry = 0;
	s_nextStep = 0;
	s_misses = 0;
	s_numPending = 0;
	s_punishments = 0;
	s_testStart = g_timerGame;
}

static bool
Tithe_Launch(Structure *refinery)
{
	const uint16 edge = Map_Server_FindLocationTile(Tools_Random_256() & 3, TITHE_HOUSE);
	const tile32 target = Tithe_LineUp(refinery);

	if (edge == 0 || Tithe_GetHouse() == NULL)
		return false;

	const tile32 from = Tile_UnpackTile(edge);
	/* The frigate is a flyer, and flyers use the same slots as the carryalls.  The
	 * slot the starport frigate has is only for that one, so take one of the others.
	 */
	uint16 index = 0;

	for (uint16 i = 10; i >= 1; i--) {
		if (!Unit_Get_ByIndex(i)->o.flags.s.used) {
			index = i;
			break;
		}
	}

	if (index == 0)
		return false;

	Unit *u = Unit_Create(index, UNIT_FRIGATE, TITHE_HOUSE, from, Tile_GetDirection(from, target));
	if (u == NULL)
		return false;

	u->o.flags.s.byScenario = true;
	u->o.seenByHouses = 0xFF;
	u->currentDestination = target;
	Unit_SetSpeed(u, 255);

	s_frigateIndex = u->o.index;
	s_refineryIndex = refinery->o.index;
	return true;
}

/* A frigate from a saved game that this knows nothing of, or one of a tax now switched off, would
 * hang there and keep its refinery for ever.
 */
static void
Tithe_RemoveStrays(void)
{
	if (g_host_type != HOSTTYPE_NONE || g_playerHouseID == TITHE_HOUSE || House_IsHuman(TITHE_HOUSE))
		return;

	for (uint16 i = 1; i <= 10; i++) {
		Unit *u = Unit_Get_ByIndex(i);

		if (u->o.flags.s.used && u->o.type == UNIT_FRIGATE && u->o.houseID == TITHE_HOUSE)
			Unit_Remove(u);
	}
}

static void
Tithe_Depart(Unit *u)
{
	Object_Script_Variable4_Clear(&u->o);
	s_turning = false;

	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];
	tile32 centre;

	/* From the pad straight on, the way it faces.  Otherwise away from the middle, the shortest way off the map. */
	centre.x = (mapInfo->minX + mapInfo->sizeX / 2) * 256;
	centre.y = (mapInfo->minY + mapInfo->sizeY / 2) * 256;

	const uint8 away = (s_state == TITHE_LANDED) ? (uint8)PAD_FACING : Tile_GetDirection(centre, u->o.position);

	s_state = TITHE_LEAVING;
	u->targetMove = 0;
	u->currentDestination = Tile_MoveByDirectionUnbounded(u->o.position, away, 64 * 256);
	Unit_SetOrientation(u, away, false, 0);
	Unit_SetSpeed(u, 255);
}

/* At the edge of the map that it is flying to. */
static bool
Tithe_NearEdge(const Unit *u)
{
	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];
	const uint16 packed = Tile_PackTile(u->o.position);
	const int x = Tile_GetPackedX(packed), y = Tile_GetPackedY(packed);

	const uint8 facing = (uint8)u->orientation[0].current;
	const bool up = (facing < 60 || facing > 196), down = (68 < facing && facing < 188);
	const bool right = (4 < facing && facing < 124), left = (132 < facing && facing < 252);

	return (left && x <= mapInfo->minX + 1) || (up && y <= mapInfo->minY + 1)
		|| (right && x >= mapInfo->minX + mapInfo->sizeX - 2) || (down && y >= mapInfo->minY + mapInfo->sizeY - 2);
}

static void
Tithe_Stop(Unit *u)
{
	u->currentDestination.x = 0;
	u->currentDestination.y = 0;
	Unit_SetSpeed(u, 0);
}

static void
Tithe_TakeCredits(House *player)
{
	player->credits -= TITHE_CREDITS;
	s_misses = 0;
	GUI_DisplayText("The Sardaukar have taken their %d credits.", 2, TITHE_CREDITS);
	Tithe_Log("paid, credits=%d", (int)player->credits);
}

/* The refinery it is coming for, or another when that is gone.  With none left it goes home: NULL. */
static Structure *
Tithe_CheckRefinery(Unit *u)
{
	Structure *s = (s_refineryIndex == STRUCTURE_INDEX_INVALID) ? NULL : Structure_Get_ByIndex(s_refineryIndex);

	if (s != NULL && s->o.flags.s.used && s->o.type == STRUCTURE_REFINERY && s->o.houseID == g_playerHouseID)
		return s;

	Object_Script_Variable4_Clear(&u->o);
	s = Tithe_FindRefinery(false);

	if (s == NULL) {
		Tithe_Log("no refinery left, leaving");
		Tithe_Depart(u);
		return NULL;
	}

	s_refineryIndex = s->o.index;
	s_waits = false;
	s_state = TITHE_INBOUND;
	return s;
}

static void
Tithe_Step(void)
{
	Unit *u = Tithe_GetFrigate();

	if (u == NULL) {
		/* Shot down on the way in or while waiting: nothing was collected, and nothing is held against the player.
		 * One that was leaving has simply flown off the map.
		 */
		if (s_state != TITHE_LEAVING)
			GUI_DisplayText("The Sardaukar frigate was destroyed.", 2);
		Tithe_Log(s_state == TITHE_LEAVING ? "frigate gone" : "frigate lost");
		Tithe_Finish();
		return;
	}

	House *player = House_Get_ByIndex(g_playerHouseID);

	switch (s_state) {
		case TITHE_INBOUND: {
			Structure *s = Tithe_CheckRefinery(u);

			if (s == NULL)
				return;

			const tile32 centre = Tithe_LineUp(s);

			if (!Tithe_Holds(u, s) && (s_waits || Tile_GetDistance(u->o.position, centre) < APPROACH_DISTANCE)) {
				Structure *mine = (player->credits >= TITHE_CREDITS) ? Tithe_Claim(u) : NULL;

				if (mine != NULL) {
					s = mine;
				} else if (!s_waits) {
					Tithe_PlanWaiting(u, s);
				}
			}

			const bool lands = Tithe_Holds(u, s);

			if (!lands)
				s_lined = s_turning = false;

			/* Above the pad, turning to face the way a harvester parks. */
			if (s_turning) {
				if (u->orientation[0].speed != 0)
					break;
				s_turning = false;
				s_lined = true;
			}

			const tile32 target = s_lined ? Tithe_Pad(s) : (lands || !s_waits) ? Tithe_LineUp(s) : s_waitTarget;
			const uint16 distance = Tile_GetDistance(u->o.position, target);
			const uint8 speed = (distance < LANDING_DISTANCE) ? 100 : 255;

			/* A straight line there, slowing down at the end. */
			u->currentDestination = target;
			Unit_SetOrientation(u, s_lined ? PAD_FACING : Tile_GetDirection(u->o.position, target), true, 0);
			if (u->movingSpeed != speed || u->speed == 0)   /* movingSpeed stays as it was in a stop. */
				Unit_SetSpeed(u, speed);

			if (distance >= 64)
				break;

			u->o.position = target;
			Tithe_Stop(u);

			if (lands && !s_lined) {
				s_turning = true;
				Unit_SetOrientation(u, PAD_FACING, false, 0);
			} else if (lands) {
				s_state = TITHE_LANDED;
				s_collectAt = g_timerGame + COLLECT_SECONDS * TICKS_PER_SECOND;
				GUI_DisplayText("A Sardaukar frigate has landed to take its %d credits.", 3, TITHE_CREDITS);
				Tithe_Log("landed on refinery %d, credits=%d", (int)s->o.index, (int)player->credits);
			} else {
				s_state = TITHE_WAITING;
				if (player->credits >= TITHE_CREDITS)
					GUI_DisplayText("The Sardaukar frigate is waiting for a free refinery.", 2);
				else
					GUI_DisplayText("The Sardaukar frigate is waiting for its %d credits.", 3, TITHE_CREDITS);
				Tithe_Log("waiting, credits=%d", (int)player->credits);
			}
			break;
		}

		case TITHE_WAITING: {
			Structure *s = Tithe_CheckRefinery(u);

			if (s == NULL)
				return;

			if (s_turning && Tithe_Holds(u, s)) {
				if (u->orientation[0].speed == 0) {
					s_turning = false;
					s_state = TITHE_INBOUND;
				}
				break;
			}
			s_turning = false;

			if (player->credits >= TITHE_CREDITS && (s = Tithe_Claim(u)) != NULL) {
				s_turning = true;
				Unit_SetOrientation(u, Tile_GetDirection(u->o.position, Tithe_LineUp(s)), false, 0);
				break;
			}

			if (g_timerGame < s_leaveAt)
				break;

			if (player->credits >= TITHE_CREDITS) {
				/* The money is there, only the refineries were busy all the time: it takes it from here. */
				Tithe_TakeCredits(player);
			} else if (++s_misses >= TITHE_MAX_MISSES) {
				s_misses = 0;
				Tithe_Log("missed %d in a row", TITHE_MAX_MISSES);
				Tithe_Punish();
			} else {
				GUI_DisplayText("No spice tax! The Sardaukar are angry (%d of %d).", 3, s_misses, TITHE_MAX_MISSES);
				Tithe_Log("missed %d of %d", s_misses, TITHE_MAX_MISSES);
			}

			Tithe_Depart(u);
			break;
		}

		case TITHE_LANDED: {
			Structure *s = Tithe_CheckRefinery(u);

			if (s == NULL)
				return;

			if (!Tithe_Holds(u, s) || player->credits < TITHE_CREDITS) {
				/* A harvester was sent in, the refinery is gone, or the money was spent: off again, to wait. */
				Tithe_Log("lifts off to wait, credits=%d", (int)player->credits);
				Object_Script_Variable4_Clear(&u->o);
				Tithe_PlanWaiting(u, s);
				s_state = TITHE_INBOUND;
				break;
			}

			if (g_timerGame >= s_collectAt) {
				Tithe_TakeCredits(player);
				Tithe_Depart(u);
			}
			break;
		}

		case TITHE_LEAVING:
			if (Tithe_NearEdge(u) || !Tile_IsValid(u->o.position)) {
				Tithe_Log("frigate gone");
				Unit_Remove(u);
				Tithe_Finish();
			}
			break;

		case TITHE_IDLE:
			break;
	}
}

/* For --test-tithe: a refinery with a harvester that goes in and out, and later no money. */
static void
Tithe_TestSetup(void)
{
	static bool s_built = false;
	static int64_t s_nextVisit = 0;
	PoolFindStruct find;

	if (!s_built) {
		const Structure *yard = Structure_FindFirst(&find, g_playerHouseID, STRUCTURE_CONSTRUCTION_YARD);
		const uint16 at = (yard == NULL) ? 0 : Tile_PackTile(yard->o.position);
		Structure *s = Tithe_FindRefinery(false);

		s_built = true;
		g_validateStrictIfZero++;
		for (int y = -6; y <= 6 && s == NULL && at != 0; y++) {
			for (int x = -6; x <= 6 && s == NULL; x++) {
				bool open = true;

				for (int k = 0; k < 20 && open; k++)
					open = Tithe_IsOpenGround(Tile_GetPackedX(at) + x + k % 5 - 1, Tile_GetPackedY(at) + y + k / 5 - 1);

				if (open)
					s = Structure_Create(STRUCTURE_INDEX_INVALID, STRUCTURE_REFINERY, g_playerHouseID, at + y * 64 + x);
			}
		}
		g_validateStrictIfZero--;
		Tithe_Log("test refinery %d", (s == NULL) ? -1 : (int)s->o.index);

		if (s != NULL)
			Structure_Server_SetState(s, STRUCTURE_STATE_IDLE);
		House_Get_ByIndex(g_playerHouseID)->credits = 1000;
	}

	/* A full harvester goes in just before the second visit, and the frigate has to wait for it. */
	if (s_visits == 2 && s_nextVisit == 0) {
		Structure *s = Tithe_FindRefinery(true);

		if (s != NULL) {
			g_validateStrictIfZero++;
			Unit *h = Unit_Create(UNIT_INDEX_INVALID, UNIT_HARVESTER, g_playerHouseID, Tile_UnpackTile(Tile_PackTile(s->o.position) - 64), 0);
			g_validateStrictIfZero--;

			s_nextVisit = 1;
			if (h != NULL) {
				h->amount = 40;
				Unit_EnterStructure(h, s);
				Tithe_Log("harvester went in, state=%d", (int)s->state);
			}
		}
	}

	if (s_visits > 2 && s_punishments == 0)
		House_Get_ByIndex(g_playerHouseID)->credits = 0;

	if (s_state == TITHE_LANDED) {
		const Structure *s = Structure_Get_ByIndex(s_refineryIndex);

		if (s->o.linkedID != 0xFF)
			Tithe_Log("FAILED: on a refinery with a harvester inside");
	}
}

void
Tithe_Tick(void)
{
	if (g_debugTestTithe && s_testStart != 0 && g_timerGame - s_testStart > 60 * 230) {
		Tithe_Log("test finished");
		exit(0);
	}

	if (g_debugTestTithe && s_punishments > 0 && g_timerGame % 600 == 0) {
		PoolFindStruct find;

		for (const Unit *u = Unit_FindFirst(&find, TITHE_HOUSE, UNIT_INVALID);
				u != NULL;
				u = Unit_FindNext(&find)) {
			if (u->o.type == UNIT_FRIGATE)
				continue;

			Tithe_Log("sardaukar type=%d action=%d pos=%d,%d notOnMap=%d hp=%d", (int)u->o.type, (int)u->actionID,
					(int)Tile_GetPackedX(Tile_PackTile(u->o.position)), (int)Tile_GetPackedY(Tile_PackTile(u->o.position)),
					(int)u->o.flags.s.isNotOnMap, (int)u->o.hitpoints);
		}
	}

	if (!Tithe_Enabled()) {
		if (s_state != TITHE_IDLE) {
			Tithe_RemoveStrays();
			Tithe_Finish();
		}
		if (g_debugTestTithe && g_timerGame % 600 == 0)
			Tithe_Log("disabled: host=%d player=%d human=%d allied=%d", (int)g_host_type, (int)g_playerHouseID,
					(int)House_IsHuman(TITHE_HOUSE), (int)House_AreAllied(TITHE_HOUSE, g_playerHouseID));
		return;
	}

	if (s_scenarioStart != g_tickScenarioStart)
		Tithe_Reset();

	Tithe_SendPending();

	if (g_debugTestTithe)
		Tithe_TestSetup();

	if (s_state == TITHE_IDLE) {
		Tithe_RemoveStrays();

		if (g_timerGame < s_nextArrival || g_timerGame < s_nextTry)
			return;

		Structure *refinery = Tithe_FindRefinery(false);

		if (refinery == NULL) {
			/* Nothing to land on. Try the next time. */
			Tithe_Log("no refinery");
			s_nextArrival = Tithe_PickupTime(++s_pickup);
			return;
		}

		if (!Tithe_Launch(refinery)) {
			Tithe_Log("launch failed");
			s_nextTry = g_timerGame + 5 * TICKS_PER_SECOND;
			return;
		}

		s_visits++;
		s_state = TITHE_INBOUND;
		s_nextArrival = Tithe_PickupTime(++s_pickup);
		s_nextStep = 0;

		GUI_DisplayText("A Sardaukar frigate is coming for the spice tax.", 2);
		Tithe_Log("launched, credits=%d", (int)House_Get_ByIndex(g_playerHouseID)->credits);
		return;
	}

	if (g_timerGame < s_nextStep)
		return;

	/* Landing needs a close watch, as the frigate moves several steps in 15 ticks, and so does
	 * waiting, to be there before the next harvester.
	 */
	s_nextStep = g_timerGame + ((s_state == TITHE_INBOUND || s_state == TITHE_WAITING) ? 1 : 15);
	Tithe_Step();
}

int
Tithe_GetPickups(int64_t *when, int max, int64_t horizon, bool *visiting)
{
	*visiting = false;

	if (!Tithe_Enabled() || s_scenarioStart != g_tickScenarioStart)
		return 0;

	*visiting = (s_state == TITHE_INBOUND || s_state == TITHE_WAITING || s_state == TITHE_LANDED);

	/* s_pickup has already moved on to the next one while the frigate is here. */
	int n = 0;

	for (int k = s_pickup; n < max; k++) {
		const int64_t t = Tithe_PickupTime(k);

		if (t >= g_timerGame + horizon)
			break;
		if (t >= g_timerGame)
			when[n++] = t;
	}

	return n;
}

bool
Tithe_GetStatus(int *credits, int *misses, bool *alert)
{
	*alert = false;

	if (!Tithe_Enabled() || s_scenarioStart != g_tickScenarioStart)
		return false;

	/* Red while the frigate is here, or once a tithe has been missed. */
	*alert = (s_state == TITHE_INBOUND || s_state == TITHE_WAITING || s_state == TITHE_LANDED || s_misses > 0);

	*credits = TITHE_CREDITS;
	*misses = s_misses;

	return true;
}

enum HouseType
Tithe_FrigateHouse(const Unit *u)
{
	/* The one with an order for the starport is a trader's, whichever house has ordered. */
	return Tithe_ControlsUnit(u) ? TITHE_HOUSE : HOUSE_MERCENARY;
}

float
Tithe_GetThrust(const Unit *u)
{
	if (!Tithe_ControlsUnit(u))
		return 0.0f;

	if (s_state == TITHE_WAITING || s_turning)
		return 1.0f;

	if (s_state != TITHE_INBOUND)
		return 0.0f;

	/* Coming down: they come on as it slows. */
	const int distance = Tile_GetDistance(u->o.position, u->currentDestination);

	if (distance >= LANDING_DISTANCE)
		return 0.0f;

	const float near = (float)(LANDING_DISTANCE - distance) / (LANDING_DISTANCE / 3);

	return (near > 1.0f) ? 1.0f : near;
}
