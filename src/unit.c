/** @file src/unit.c %Unit routines. */

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "enum_string.h"
#include "types.h"
#include "os/common.h"
#include "os/math.h"
#include "os/strings.h"

#include "unit.h"

#include "ai.h"
#include "animation.h"
#include "audio/audio.h"
#include "config.h"
#include "enhancement.h"
#include "explosion.h"
#include "newui/viewport.h"
#include "video/video_a5.h"
#include "gui/gui.h"
#include "gui/widget.h"
#include "house.h"
#include "map.h"
#include "net/net.h"
#include "net/server.h"
#include "newui/actionpanel.h"
#include "newui/menubar.h"
#include "opendune.h"
#include "pool/pool.h"
#include "pool/pool_house.h"
#include "pool/pool_structure.h"
#include "pool/pool_unit.h"
#include "pool/pool_team.h"
#include "scenario.h"
#include "sprites.h"
#include "string.h"
#include "structure.h"
#include "table/locale.h"
#include "table/sound.h"
#include "team.h"
#include "tile.h"
#include "daynight.h"
#include "patrol.h"
#include "timer/timer.h"
#include "tools/coord.h"
#include "tools/random_lcg.h"
#include "net/client.h"
#include "tools/encoded_index.h"
#include "tools/orientation.h"
#include "tools/random_general.h"
#include "airwing.h"
#include "msglog.h"
#include "remains.h"
#include "replicamode.h"
#include "tithe.h"
#include "thumper.h"


Unit *g_unitActive = NULL;
static Unit *g_unitSelected[MAX_SELECTABLE_UNITS];

/**
 * Number of units of each type available at the starport.
 * \c 0 means not available, \c -1 means \c 0 units, \c >0 means that number of units available.
 */
int16 g_starportAvailable[UNIT_MAX];

Unit *
Unit_FirstSelected(int *iter)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i]) {
			if (iter != NULL)
				*iter = i;

			return g_unitSelected[i];
		}
	}

	if (iter != NULL)
		*iter = 0;

	return NULL;
}

Unit *
Unit_NextSelected(int *iter)
{
	for (int i = *iter + 1; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i]) {
			*iter = i;
			return g_unitSelected[i];
		}
	}

	*iter = 0;
	return NULL;
}

bool
Unit_IsSelected(const Unit *unit)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i] == unit)
			return true;
	}

	return false;
}

bool
Unit_AnySelected(void)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i] != NULL)
			return true;
	}

	return false;
}

void
Unit_AddSelected(Unit *unit)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i] == NULL) {
			g_unitSelected[i] = unit;
			return;
		}
	}
}

void
Unit_Unselect(const Unit *unit)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i] == unit) {
			g_unitSelected[i] = NULL;
			break;
		}
	}

	if ((g_selectionType == SELECTIONTYPE_UNIT) && !Unit_AnySelected()) {
		/* ENHANCEMENT -- When a unit enters or deploys into a
		 * structure, the last tile the Unit was on becomes selected
		 * rather than the entire Structure.
		 */
		if (enhancement_fix_selection_after_entering_structure)
			Map_SetSelection(Tile_PackTile(unit->o.position));

		GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
	}
}

void
Unit_SelectType(enum UnitType type)
{
	PoolFindStruct find;
	Unit *u = Unit_FindFirst(&find, g_playerHouseID, type);
	while (u != NULL) {
		int x, y;
		if (Map_IsPositionInViewport(u->o.position, &x, &y)) {		
			Unit_AddSelected(u);
		}
		u = Unit_FindNext(&find);
	}
}

void
Unit_UnselectType(enum UnitType type)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i] == NULL) continue;
		if (g_unitSelected[i]->o.type == type && g_unitSelected[i]->o.houseID == g_playerHouseID) {
			g_unitSelected[i] = NULL;
		}
	}

	if ((g_selectionType == SELECTIONTYPE_UNIT) && !Unit_AnySelected()) {
		GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
	}
}

void
Unit_UnselectAllButKeepType(enum UnitType type)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i] == NULL) continue;
		if (g_unitSelected[i]->o.type != type || g_unitSelected[i]->o.houseID != g_playerHouseID) {
			g_unitSelected[i] = NULL;
		}
	}

	if ((g_selectionType == SELECTIONTYPE_UNIT) && !Unit_AnySelected()) {
		GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
	}
}

void
Unit_UnselectAll(void)
{
	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		g_unitSelected[i] = NULL;
	}

	if (g_selectionType == SELECTIONTYPE_UNIT)
		GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
}

Unit *
Unit_GetForActionPanel(void)
{
	/* Select a representative unit for the action panel. */
	const int priority_table[] = {
		-9, /* UNIT_CARRYALL */
		-9, /* UNIT_ORNITHOPTER */
		15, /* UNIT_INFANTRY */
		20, /* UNIT_TROOPERS */
		 5, /* UNIT_SOLDIER */
		10, /* UNIT_TROOPER */
		-1, /* UNIT_SABOTEUR: sabotage instead of attack */
		60, /* UNIT_LAUNCHER */
		65, /* UNIT_DEVIATOR */
		50, /* UNIT_TANK */
		70, /* UNIT_SIEGE_TANK */
		90, /* UNIT_DEVASTATOR: will destruct! */
		80, /* UNIT_SONIC_TANK */
		30, /* UNIT_TRIKE */
		35, /* UNIT_RAIDER_TRIKE */
		40, /* UNIT_QUAD */
		-2, /* UNIT_HARVESTER: harvest instead of attack */
		-3, /* UNIT_MCV: deploy instead of attack */
	};

	Unit *u;
	Unit *best_unit = NULL;
	int best_priority = -1000;
	int iter;

	for (u = Unit_FirstSelected(&iter); u != NULL; u = Unit_NextSelected(&iter)) {
		int priority = -9;

		if (u->o.type <= UNIT_MCV) {
			priority = priority_table[u->o.type];

			if (Unit_GetHouseID(u) == g_playerHouseID)
				priority += 100;
		}

		if (best_priority < priority) {
			best_priority = priority;
			best_unit = u;
		}
	}

	return best_unit;
}

enum UnitActionType
Unit_GetSimilarAction(const uint16 *actions, enum UnitActionType actionID)
{
	enum UnitActionType secondary_action = ACTION_INVALID;

	for (int i = 0; i < 4; i++) {
		if (actionID == actions[i])
			return actionID;

		if (secondary_action != ACTION_INVALID)
			continue;

		if ((actionID == ACTION_ATTACK  && actions[i] == ACTION_HARVEST)
		 || (actionID == ACTION_HARVEST && actions[i] == ACTION_ATTACK)
		 || (actionID == ACTION_RETREAT && actions[i] == ACTION_RETURN)
		 || (actionID == ACTION_RETURN  && actions[i] == ACTION_RETREAT)
		 || (actionID == ACTION_GUARD   && actions[i] == ACTION_STOP)
		 || (actionID == ACTION_STOP    && actions[i] == ACTION_GUARD)) {
			secondary_action = actionID;
		}
	}

	return secondary_action;
}

/**
 * Rotate a unit (or his top).
 *
 * @param unit The Unit to operate on.
 * @param level 0 = base, 1 = top (turret etc).
 */
static void Unit_Rotate(Unit *unit, uint16 level)
{
	int8 target;
	int8 current;
	int8 newCurrent;
	int16 diff;

	assert(level == 0 || level == 1);

	if (unit->orientation[level].speed == 0) return;

	target = unit->orientation[level].target;
	current = unit->orientation[level].current;
	diff = target - current;

	if (diff > 128) diff -= 256;
	if (diff < -128) diff += 256;
	diff = abs(diff);

	newCurrent = current + unit->orientation[level].speed;

	if (abs(unit->orientation[level].speed) >= diff) {
		unit->orientation[level].speed = 0;
		newCurrent = target;
	}

	unit->orientation[level].current = newCurrent;

	if (Orientation_256To16(newCurrent) == Orientation_256To16(current) && Orientation_256To8(newCurrent) == Orientation_256To8(current)) return;

	Unit_UpdateMap(2, unit);
}

tile32
Unit_GetNextDestination(const Unit *u)
{
	if ((enhancement_true_game_speed_adjustment && u->speedPerTick == 255) ||
		(u->speedRemainder + Tools_AdjustToGameSpeed(u->speedPerTick, 1, 255, false) > 0xFF)) {
		const int dist = min(u->speed, Tile_GetDistance(u->o.position, u->currentDestination) + 16);

		return Tile_MoveByDirectionUnbounded(u->o.position, u->orientation[0].current, dist);
	} else {
		return u->o.position;
	}
}

static void Unit_MovementTick(Unit *unit)
{
	uint16 speed;

	unit->lastPosition = Unit_GetNextDestination(unit);

	if (unit->speed == 0) return;

	/* ENHANCEMENT -- always move units with maximum speedPerTick. */
	if (enhancement_true_game_speed_adjustment && unit->speedPerTick == 255) {
		speed = unit->speedRemainder + 256;
	} else {
		speed = unit->speedRemainder + Tools_AdjustToGameSpeed(unit->speedPerTick, 1, 255, false);
	}

	if (speed > 0xFF) {
		Unit_Move(unit, min(unit->speed, Tile_GetDistance(unit->o.position, unit->currentDestination) + 16));
	}

	unit->speedRemainder = speed & 0xFF;
}

// Replica Count unit function
static uint16 Unit_CountUnits(enum HouseType houseID, enum UnitType unit_type) {
	uint16 count = 0;
	PoolFindStruct find;

	/* Worms under the sand are off the map, but still count. */
	if (unit_type == UNIT_SANDWORM) g_validateStrictIfZero++;

	for (Unit *target = Unit_FindFirst(&find, houseID, unit_type);
			target != NULL;
			target = Unit_FindNext(&find)) {
		count++;
	}

	if (unit_type == UNIT_SANDWORM) g_validateStrictIfZero--;

	return count;
}

/* Sandworms that can't reach their target give up on it.  If a worm has a
 * target it is not next to, and hasn't moved for a while, the target is
 * ignored by that worm for a minute and it picks another one.
 */
#define SANDWORM_STUCK_SECONDS 6     /* No nearer its target in this long: it gives up on it. */
#define SANDWORM_IGNORE_SECONDS 60

typedef struct SandwormProgress {
	uint16 packed;          /* Tile the worm was last seen on. */
	int64_t since;          /* When it arrived there. */
	uint16 ignoredTarget;   /* Encoded target given up on. */
	int64_t ignoreUntil;
	uint16 tracked;         /* The target the closest distance (packed) is for. */
	int64_t idleSince;      /* When it last had nothing to go for, or 0. */
	int64_t sleepUntil;     /* Under the sand until then, or 0. */
	int64_t nextWander;     /* When it may pick a new place to wander to. */
	bool wandering;         /* Going to a place picked by Unit_Sandworm_Think: */
	uint16 wanderTarget;    /* this one, an encoded tile. */
	bool opening;           /* Under the sand for the start of the mission. */
} SandwormProgress;

static SandwormProgress s_wormProgress[UNIT_INDEX_MAX_RAISED];

static Unit *Unit_Sandworm_FindTarget(Unit *unit, bool anyRegion);
static void Unit_Sandworm_Think(Unit *worm);
static void Unit_Sandworm_WakeUp(void);
static int64_t Unit_Sandworm_QuietUntil(void);
static void Unit_Sandworm_KeepQuiet(void);
static int Unit_Sandworm_CountAsleep(void);

void
Unit_Sandworm_ResetProgress(void)
{
	memset(s_wormProgress, 0, sizeof(s_wormProgress));
}

static bool
Unit_Sandworm_IsIgnored(const Unit *worm, const Unit *target)
{
	const SandwormProgress *p = &s_wormProgress[worm->o.index];

	return (p->ignoredTarget != 0)
		&& (g_timerGame < p->ignoreUntil)
		&& (p->ignoredTarget == Tools_Index_Encode(target->o.index, IT_UNIT));
}

/* Replica: the stretches of sand a worm can get across, so that worms only go
 * for what they can reach.  Each tile a worm can move on is numbered by the
 * stretch of sand it is in; rock, walls and buildings are 0.  Worked out again
 * every so often, as buildings go up and come down.
 */
#define SANDWORM_REGION_SECONDS 10

static uint16 s_wormRegion[64 * 64];
static int64_t s_wormRegionTime = -1;

static bool
Unit_Sandworm_Passable(uint16 packed)
{
	if (!Map_IsValidPosition(packed) || g_map[packed].hasStructure)
		return false;

	return g_table_landscapeInfo[Map_GetLandscapeType(packed)].movementSpeed[MOVEMENT_SLITHER] != 0;
}

static void
Unit_Sandworm_UpdateRegions(void)
{
	if (s_wormRegionTime >= g_tickScenarioStart && s_wormRegionTime <= g_timerGame
			&& g_timerGame - s_wormRegionTime < 60 * SANDWORM_REGION_SECONDS)
		return;

	s_wormRegionTime = g_timerGame;
	memset(s_wormRegion, 0, sizeof(s_wormRegion));

	static uint16 stack[64 * 64];
	uint16 region = 0;

	for (uint16 start = 0; start < 64 * 64; start++) {
		if (s_wormRegion[start] != 0 || !Unit_Sandworm_Passable(start))
			continue;

		/* A new stretch: flood it. */
		int top = 0;

		region++;
		s_wormRegion[start] = region;
		stack[top++] = start;

		while (top > 0) {
			const uint16 p = stack[--top];
			const int x = Tile_GetPackedX(p), y = Tile_GetPackedY(p);
			static const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };

			for (int k = 0; k < 4; k++) {
				const int nx = x + dx[k], ny = y + dy[k];

				if (nx < 0 || ny < 0 || nx >= 64 || ny >= 64)
					continue;

				const uint16 n = Tile_PackXY(nx, ny);

				if (s_wormRegion[n] == 0 && Unit_Sandworm_Passable(n)) {
					s_wormRegion[n] = region;
					stack[top++] = n;
				}
			}
		}
	}
}

bool
Unit_Sandworm_CanReach(const Unit *worm, uint16 packed)
{
	Unit_Sandworm_UpdateRegions();

	const uint16 from = s_wormRegion[Tile_PackTile(worm->o.position)];

	/* A worm somewhere odd (just come up, say): let it try. */
	return from == 0 || from == s_wormRegion[packed];
}

static void
Unit_Sandworm_CheckStuck(Unit *worm)
{
	SandwormProgress *p = &s_wormProgress[worm->o.index];

	if (p->since > g_timerGame)
		p->since = g_timerGame;

	if (worm->targetAttack == 0) {
		p->since = g_timerGame;
		p->packed = 0xFFFF;
		return;
	}

	/* Next to the target: it is eating, not stuck. */
	const uint16 distance = Tile_GetDistance(worm->o.position, Tools_Index_GetTile(worm->targetAttack));

	if (distance <= 2 * 256) {
		p->since = g_timerGame;
		return;
	}

	/* Getting closer (p->packed keeps the closest it has been, in tiles):
	 * progress.  Moving about without getting any closer is being stuck too.
	 */
	if (p->tracked != worm->targetAttack || p->packed == 0xFFFF || distance / 256 < p->packed) {
		p->tracked = worm->targetAttack;
		p->packed = distance / 256;
		p->since = g_timerGame;
		return;
	}

	if (g_timerGame - p->since < Tools_AdjustToGameSpeed(60 * SANDWORM_STUCK_SECONDS, 1, 0xFFFF, true))
		return;

	p->packed = 0xFFFF;

	p->ignoredTarget = worm->targetAttack;
	p->ignoreUntil = g_timerGame + Tools_AdjustToGameSpeed(60 * SANDWORM_IGNORE_SECONDS, 1, 0xFFFF, true);
	p->since = g_timerGame;

	/* Drop the target and restart the script, which finds a new one. */
	worm->targetAttack = 0;
	worm->targetMove = 0;
	worm->currentDestination.x = 0;
	worm->currentDestination.y = 0;
	Unit_Server_SetAction(worm, worm->actionID);
}

/* Debug test (--test-panel): select an enemy unit with the Locate line on,
 * then one of the player's units, taking a screenshot of each.
 */
void
Unit_DebugTestPanel(void)
{
	static int state = 0;
	static int64_t stateTick;
	static uint16 enemyIndex = UNIT_INDEX_INVALID;

	if (state == 0) {
		stateTick = g_timerGame;
		state = 1;
		return;
	}

	if (state == 1 && g_timerGame - stateTick > 180) {
		PoolFindStruct find;
		Unit *enemy = NULL;
		const Structure *yard = Structure_FindFirst(&find, g_playerHouseID, STRUCTURE_CONSTRUCTION_YARD);

		for (Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
				u != NULL;
				u = Unit_FindNext(&find)) {
			if (u->o.houseID == g_playerHouseID || u->o.type > UNIT_MCV || u->o.flags.s.isNotOnMap)
				continue;

			/* A tank, so the panel has stats worth showing. */
			if (u->o.type != UNIT_TANK)
				continue;

			enemy = u;
			break;
		}

		if (enemy == NULL || yard == NULL) {
			FILE *log = fopen("panel_test.log", "w");

			if (log != NULL) {
				int total = 0;
				for (Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID); u != NULL; u = Unit_FindNext(&find)) {
					fprintf(log, "unit %u type %u house %u onMap %d\n", u->o.index, u->o.type, u->o.houseID, !u->o.flags.s.isNotOnMap);
					total++;
				}
				fprintf(log, "%d units; enemy %s, yard %s\n", total, enemy ? "found" : "MISSING", yard ? "found" : "MISSING");
				fclose(log);
			}

			exit(1);
		}

		/* Look at the player's base, so the line has some length. */
		Map_CentreViewport(TILE_SIZE * Tile_GetPackedX(Tile_PackTile(yard->o.position)),
				TILE_SIZE * Tile_GetPackedY(Tile_PackTile(yard->o.position)));

		Unit_UnselectAll();
		Unit_Select(enemy);
		GUI_ChangeSelectionType(SELECTIONTYPE_UNIT);

		/* Give it something to aim at, so there is a line to show. */
		enemy->targetAttack = Tools_Index_Encode(yard->o.index, IT_STRUCTURE);

		enemyIndex = enemy->o.index;
		stateTick = g_timerGame;
		state = 2;
		return;
	}

	if (state == 2 && g_timerGame - stateTick > 120) {
		VideoA5_CaptureScreenshot();
		stateTick = g_timerGame;
		state = 21;
		return;
	}

	/* The same enemy unit again, now with the Locate line switched on. */
	if (state == 21 && g_timerGame - stateTick > 120) {
		Viewport_LocateToggle(Unit_Get_ByIndex(enemyIndex));
		stateTick = g_timerGame;
		state = 22;
		return;
	}

	if (state == 22 && g_timerGame - stateTick > 120) {
		VideoA5_CaptureScreenshot();
		stateTick = g_timerGame;
		state = 3;
		return;
	}

	if (state == 3 && g_timerGame - stateTick > 120) {
		PoolFindStruct find;
		Unit *own = Unit_FindFirst(&find, g_playerHouseID, UNIT_TANK);

		if (own == NULL) own = Unit_FindFirst(&find, g_playerHouseID, UNIT_INVALID);
		if (own == NULL) exit(1);

		Unit_UnselectAll();
		Unit_Select(own);
		GUI_ChangeSelectionType(SELECTIONTYPE_UNIT);

		stateTick = g_timerGame;
		state = 4;
		return;
	}

	if (state == 4 && g_timerGame - stateTick > 120) {
		VideoA5_CaptureScreenshot();
		stateTick = g_timerGame;
		state = 5;
		return;
	}

	if (state == 5 && g_timerGame - stateTick > 120)
		exit(0);

	(void)enemyIndex;
}

/* Debug test (--test-orders): play with the player's units as someone clicking
 * would.  Every half second a unit is selected, which says its selection line,
 * and sent to a random place nearby, which says its acknowledgement, and the view
 * follows it.  Survives a few minutes, then quits.  A crash fails the test.
 */
void
Unit_DebugTestOrders(void)
{
	static int state = 0;
	static int64_t startTick, nextTick;
	static int orders = 0;

	if (state == 0) {
		startTick = g_timerGame;
		nextTick = g_timerGame + 120;
		state = 1;
		return;
	}

	/* A line every ten seconds, so a stuck game shows where it got to. */
	static int64_t nextLog = 0;

	if (g_timerGame >= nextLog) {
		FILE *log = fopen("orders_test.log", "a");

		nextLog = g_timerGame + 600;

		if (log != NULL) {
			PoolFindStruct findLog;
			int mine = 0, others = 0;

			for (Unit *e = Unit_FindFirst(&findLog, HOUSE_INVALID, UNIT_INVALID); e != NULL; e = Unit_FindNext(&findLog)) {
				if (e->o.houseID == g_playerHouseID) mine++; else others++;
			}

			fprintf(log, "t=%ds orders=%d mode=%d overlay=%d player units=%d other units=%d\n",
					(int)((g_timerGame - startTick) / 60), orders, (int)g_gameMode, (int)g_gameOverlay, mine, others);
			fclose(log);
		}
	}

	/* The player lost everything: that is the end of the game, not a hang. */
	if (g_gameMode != GM_NORMAL || g_gameOverlay == GAMEOVERLAY_LOSE || g_gameOverlay == GAMEOVERLAY_WIN
			|| g_timerGame - startTick > 60 * 100) {
		FILE *log = fopen("orders_test.log", "a");

		if (log != NULL) {
			fprintf(log, "finished: %d orders given, game mode %d\n", orders, (int)g_gameMode);
			fclose(log);
		}

		exit(0);
	}

	if (g_timerGame < nextTick)
		return;

	nextTick = g_timerGame + 30;

	PoolFindStruct find;
	Unit *candidates[64];
	int count = 0;

	for (Unit *u = Unit_FindFirst(&find, g_playerHouseID, UNIT_INVALID);
			u != NULL && count < 64;
			u = Unit_FindNext(&find)) {
		if (u->o.flags.s.isNotOnMap || u->o.type == UNIT_SANDWORM || !g_table_unitInfo[u->o.type].flags.isNormalUnit)
			continue;

		candidates[count++] = u;
	}

	if (count == 0)
		return;

	Unit *u = candidates[Tools_RandomLCG_Range(0, count - 1)];

	/* Now and then, a few enemy tanks next to it that hunt, so there is a fight:
	 * bullets, hits, explosions and wrecks.
	 */
	if ((orders % 60) == 0) {
		const enum HouseType enemyHouse = (g_playerHouseID == HOUSE_HARKONNEN) ? HOUSE_ATREIDES : HOUSE_HARKONNEN;
		const int bx = Tile_GetPackedX(Tile_PackTile(u->o.position));
		const int by = Tile_GetPackedY(Tile_PackTile(u->o.position));

		for (int i = 0; i < 3; i++) {
			const int ex = bx + 3 + i, ey = by + (i - 1) * 2;

			if (ex < 0 || ey < 0 || ex >= MAP_SIZE_MAX || ey >= MAP_SIZE_MAX)
				continue;

			Unit *enemy = Unit_Create(UNIT_INDEX_INVALID, UNIT_TANK, enemyHouse, Tile_Center(Tile_UnpackTile(Tile_PackXY(ex, ey))), 0);

			if (enemy != NULL) {
				enemy->o.seenByHouses = 0xFF;
				Unit_Server_SetAction(enemy, ACTION_HUNT);
			}
		}
	}

	Unit_UnselectAll();
	Unit_Select(u);
	GUI_ChangeSelectionType(SELECTIONTYPE_UNIT);

	/* Every other order is an attack on the nearest enemy unit. */
	if ((orders & 1) == 1) {
		Unit *nearest = NULL;
		uint16 best = 0xFFFF;

		for (Unit *e = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID); e != NULL; e = Unit_FindNext(&find)) {
			if (e->o.houseID == g_playerHouseID || e->o.flags.s.isNotOnMap || e->o.type == UNIT_SANDWORM)
				continue;

			const uint16 d = Tile_GetDistanceRoundedUp(u->o.position, e->o.position);

			if (d < best) {
				best = d;
				nearest = e;
			}
		}

		if (nearest != NULL) {
			Client_Send_IssueUnitAction(ACTION_ATTACK, Tools_Index_Encode(nearest->o.index, IT_UNIT), &u->o);
			Audio_PlayRadioVoice(u->o.index, RADIO_ACKNOWLEDGE);
			orders++;
			return;
		}
	}

	const int x = Tile_GetPackedX(Tile_PackTile(u->o.position)) + (int)Tools_RandomLCG_Range(0, 12) - 6;
	const int y = Tile_GetPackedY(Tile_PackTile(u->o.position)) + (int)Tools_RandomLCG_Range(0, 12) - 6;

	if (x >= 0 && y >= 0 && x < MAP_SIZE_MAX && y < MAP_SIZE_MAX) {
		const uint16 packed = Tile_PackXY(x, y);

		Client_Send_IssueUnitAction(ACTION_MOVE, Tools_Index_Encode(packed, IT_TILE), &u->o);
		Audio_PlayRadioVoice(u->o.index, RADIO_ACKNOWLEDGE);
		orders++;
	}

	Map_CentreViewport(TILE_SIZE * Tile_GetPackedX(Tile_PackTile(u->o.position)),
			TILE_SIZE * Tile_GetPackedY(Tile_PackTile(u->o.position)));
}

/* Debug test (--test-worm): put worms with each of the three behaviours next
 * to a stationary and to a moving tank, all on sand, and log what the worms
 * do about it to worm_test.log.  --test-worm-harvesters instead gives the
 * player five harvesters, and logs what the game's own worms do.
 */
#define WORM_TEST_SCENARIOS 6

void
Unit_DebugTestWorm(void)
{
	static int state = 0;
	static int64_t startTick;
	static FILE *log;
	static uint16 tankIndex[WORM_TEST_SCENARIOS];
	static uint16 wormIndex[WORM_TEST_SCENARIOS];
	static uint16 eastTile[WORM_TEST_SCENARIOS];  /* Where a moving tank turns round. */
	static uint16 westTile[WORM_TEST_SCENARIOS];
	static int64_t eatenAt[WORM_TEST_SCENARIOS];
	static int64_t nextReport;
	const enum UnitActionType actions[3] = { ACTION_HUNT, ACTION_AMBUSH, ACTION_AREA_GUARD };
	const enum UnitType testType[WORM_TEST_SCENARIOS] = {
		UNIT_TRIKE, UNIT_QUAD, UNIT_RAIDER_TRIKE, UNIT_TRIKE, UNIT_QUAD, UNIT_RAIDER_TRIKE
	};
	const char *actionNames[3] = { "hunt", "ambush", "area guard" };

	if (state == 0) {
		log = fopen("worm_test.log", "w");
		startTick = g_timerGame;
		state = 1;
		return;
	}

	if (state == 1) {
		const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];
		int found = 0;
		int lastY = -100;

		if (g_timerGame - startTick < 180)
			return;

		/* --test-worm-respawn: kill every worm, then watch them come back. */
		if (g_debugTestWorm == 3) {
			PoolFindStruct find;
			int removed = 0;

			for (Unit *u = Unit_FindFirst(&find, HOUSE_FREMEN, UNIT_SANDWORM); u != NULL; u = Unit_FindNext(&find)) {
				Unit_Remove(u);
				removed++;
			}

			fprintf(log, "removed %d worms; respawn wait is 10 seconds for this test\n", removed);
			fflush(log);
			startTick = g_timerGame;
			nextReport = g_timerGame;
			state = 4;
			return;
		}

		/* Pairs of sand tiles 8 tiles apart, at least four rows from each other. */
		uint16 tankTile[WORM_TEST_SCENARIOS], wormTile[WORM_TEST_SCENARIOS];

		for (int y = mapInfo->minY + 2; y < mapInfo->minY + mapInfo->sizeY - 2 && found < WORM_TEST_SCENARIOS; y++) {
			if (y - lastY < 3) continue;

			for (int x = mapInfo->minX + 2; x < mapInfo->minX + mapInfo->sizeX - 14; x++) {
				bool ok = true;

				/* Sand and free all the way from the tank to the worm and a few tiles beyond. */
				for (int k = 0; k <= 9 && ok; k++) {
					const uint16 packed = Tile_PackXY(x + k, y);

					if (g_map[packed].hasStructure || Unit_Get_ByPackedTile(packed) != NULL
							|| Map_GetLandscapeType(packed) != LST_NORMAL_SAND)
						ok = false;
				}

				if (!ok) continue;

				tankTile[found] = Tile_PackXY(x + 1, y);
				wormTile[found] = Tile_PackXY(x + 8, y);
				westTile[found] = Tile_PackXY(x, y);
				eastTile[found] = Tile_PackXY(x + 5, y);
				found++;
				lastY = y;
				break;
			}
		}

		fprintf(log, "found %d of %d places on sand\n", found, WORM_TEST_SCENARIOS);

		if (g_debugTestWorm == 2) {
			for (int i = 0; i < 5 && found > 0; i++) {
				const uint16 packed = Tile_PackXY(Tile_GetPackedX(westTile[0]) + i, Tile_GetPackedY(westTile[0]));
				Unit *h = Unit_Create(UNIT_INDEX_INVALID, UNIT_HARVESTER, g_playerHouseID, Tile_Center(Tile_UnpackTile(packed)), 0);

				fprintf(log, "harvester %d at tile %d,%d: %s\n", i, Tile_GetPackedX(packed), Tile_GetPackedY(packed),
						(h != NULL) ? "created" : "FAILED");
			}

			fflush(log);
			startTick = g_timerGame;
			nextReport = g_timerGame;
			state = 3;
			return;
		}

		for (int i = 0; i < found; i++) {
			const bool moving = (i >= 3);
			Unit *tank = Unit_Create(UNIT_INDEX_INVALID, testType[i], g_playerHouseID, Tile_Center(Tile_UnpackTile(tankTile[i])), 0);
			Unit *worm = Unit_Create(UNIT_INDEX_INVALID, UNIT_SANDWORM, HOUSE_FREMEN, Tile_Center(Tile_UnpackTile(wormTile[i])), 0);

			tankIndex[i] = (tank != NULL) ? tank->o.index : UNIT_INDEX_INVALID;
			wormIndex[i] = (worm != NULL) ? worm->o.index : UNIT_INDEX_INVALID;

			if (worm != NULL) {
				worm->amount = 2;
				worm->o.seenByHouses = 0xFF;
				Unit_Server_SetAction(worm, actions[0]); /* All hunt, as the game's own worms do. */
			}

			if (tank != NULL && moving) {
				Unit_Server_SetAction(tank, ACTION_MOVE);
				tank->targetMove = Tools_Index_Encode(eastTile[i], IT_TILE);
			}

			fprintf(log, "scenario %d: %s worm %s, %s %s %s\n", i, actionNames[0], worm ? "created" : "FAILED",
					moving ? "moving" : "stationary", g_table_unitInfo[testType[i]].o.name, tank ? "created" : "FAILED");
		}

		fflush(log);
		startTick = g_timerGame;
		nextReport = g_timerGame;
		state = 2;
		return;
	}

	if (state == 2 && g_timerGame >= nextReport) {
		const int t = (int)((g_timerGame - startTick) / 60);

		nextReport = g_timerGame + 60;
		fprintf(log, "t=%d", t);

		for (int i = 0; i < WORM_TEST_SCENARIOS; i++) {
			const Unit *tank = (tankIndex[i] != UNIT_INDEX_INVALID) ? Unit_Get_ByIndex(tankIndex[i]) : NULL;
			const Unit *worm = (wormIndex[i] != UNIT_INDEX_INVALID) ? Unit_Get_ByIndex(wormIndex[i]) : NULL;
			const bool tankAlive = (tank != NULL && tank->o.flags.s.used && tank->o.type == testType[i]);
			const bool wormAlive = (worm != NULL && worm->o.flags.s.used && worm->o.type == UNIT_SANDWORM);

			if (!tankAlive && eatenAt[i] == 0) eatenAt[i] = t + 1;

			fprintf(log, " | #%d %s", i, tankAlive ? "tank" : "EATEN");

			if (wormAlive) {
				fprintf(log, " worm %+d,%+d tgt %u fd %u d %d",
						tankAlive ? ((int)worm->o.position.x - (int)tank->o.position.x) / 16 : 0,
						tankAlive ? ((int)worm->o.position.y - (int)tank->o.position.y) / 16 : 0,
						worm->targetAttack, worm->fireDelay, (int)worm->o.script.delay);
			} else {
				fprintf(log, " worm gone");
			}

			/* Keep the moving tanks moving back and forth. */
			if (tankAlive && i >= 3 && !Unit_IsMoving(tank) && tank->targetMove == 0) {
				Unit *mt = Unit_Get_ByIndex(tankIndex[i]);
				const uint16 here = Tile_PackTile(mt->o.position);

				Unit_Server_SetAction(mt, ACTION_MOVE);
				mt->targetMove = Tools_Index_Encode((Tile_GetPackedX(here) >= Tile_GetPackedX(eastTile[i])) ? westTile[i] : eastTile[i], IT_TILE);
			}
		}

		fprintf(log, "\n");
		fflush(log);

		if (t >= 80) {
			fprintf(log, "finished; eaten at:");
			for (int i = 0; i < WORM_TEST_SCENARIOS; i++) {
				if (eatenAt[i] != 0) fprintf(log, " #%d t=%d", i, (int)eatenAt[i]); else fprintf(log, " #%d never", i);
			}
			fprintf(log, "\n");
			fclose(log);
			exit(0);
		}
	}

	/* --test-worm-respawn: how many worms there are, second by second. */
	if (state == 4) {
		if (g_timerGame >= nextReport) {
			PoolFindStruct find;

			nextReport = g_timerGame + 60;
			fprintf(log, "t=%d worms:", (int)((g_timerGame - startTick) / 60));

			for (const Unit *u = Unit_FindFirst(&find, HOUSE_FREMEN, UNIT_SANDWORM); u != NULL; u = Unit_FindNext(&find)) {
				fprintf(log, " [%u %s action %d amount %d]", u->o.index, u->o.flags.s.isNotOnMap ? "OFF-MAP" : "on map",
						u->actionID, u->amount);
			}

			fprintf(log, "\n");
			fflush(log);
		}

		if (g_timerGame - startTick > 60 * 40) {
			fclose(log);
			exit(0);
		}

		return;
	}

	/* --test-worm-harvesters: five harvesters, and the game's own worm logic. */
	if (state == 3) {
		if (g_timerGame >= nextReport) {
			PoolFindStruct find;
			int harvesters = 0;

			nextReport = g_timerGame + 60;

			for (const Unit *u = Unit_FindFirst(&find, g_playerHouseID, UNIT_HARVESTER); u != NULL; u = Unit_FindNext(&find))
				harvesters++;

			fprintf(log, "t=%d harvesters %d, worms:", (int)((g_timerGame - startTick) / 60), harvesters);

			for (const Unit *u = Unit_FindFirst(&find, HOUSE_FREMEN, UNIT_SANDWORM); u != NULL; u = Unit_FindNext(&find)) {
				fprintf(log, " [%u %s at %d,%d action %d target %u fireDelay %u delay %d amount %d speed %u]",
						u->o.index, u->o.flags.s.isNotOnMap ? "OFF-MAP" : "on map",
						Tile_GetPackedX(Tile_PackTile(u->o.position)), Tile_GetPackedY(Tile_PackTile(u->o.position)),
						u->actionID, u->targetAttack, u->fireDelay, (int)u->o.script.delay, u->amount, u->speed);
			}

			fprintf(log, "\n");
			fflush(log);
		}

		if (g_timerGame - startTick > 60 * 90) {
			fclose(log);
			exit(0);
		}
	}
}

/* Replica: when the sandworms are all gone, a couple come back after six to
 * eight minutes, hunting.  With many harvesters (the worm threat is high) the
 * worms are spawned elsewhere, up to one per harvester, so this only applies
 * when it is not.  It only brings worms back to a map that had some, and not
 * in the first three missions.
 */
static int s_wormRespawnTestSeconds = 0;  /* --test-worm-respawn: a short wait instead. */

void
Unit_Debug_SetWormRespawnSeconds(int seconds)
{
	s_wormRespawnTestSeconds = seconds;
}

static void
Unit_SandwormRespawn(void)
{
	if (!g_replicaMode)
		return;

	static int64_t scenarioStart = -1;
	static bool sawWorms = false;
	static int64_t respawnAt = 0;

	if (scenarioStart != g_tickScenarioStart) {
		scenarioStart = g_tickScenarioStart;
		sawWorms = false;
		respawnAt = 0;
	}

	if (Unit_CountUnits(HOUSE_FREMEN, UNIT_SANDWORM) > 0) {
		sawWorms = true;
		respawnAt = 0;
		return;
	}

	/* Not in the first three missions of a campaign (mission N is campaign
	 * level N - 1), which are meant to be easy.
	 */
	if (g_campaignID < 3)
		return;

	if (!sawWorms || Unit_SandwormsHuntHarvesters(NULL) || g_timerGame < Unit_Sandworm_QuietUntil())
		return;

	if (respawnAt == 0) {
		const int seconds = (s_wormRespawnTestSeconds > 0) ? s_wormRespawnTestSeconds : 360 + (Tools_Random_256() % 121);

		respawnAt = g_timerGame + 60 * seconds;
		return;
	}

	if (g_timerGame < respawnAt)
		return;

	/* One or two. */
	const int count = 1 + (Tools_Random_256() & 1);

	for (int i = 0; i < count; i++) {
		Unit *unit = Unit_CreateWrapper(HOUSE_FREMEN, UNIT_SANDWORM, 0);

		if (unit != NULL && unit->o.type == UNIT_SANDWORM) {
			unit->amount = 2;
			Unit_Server_SetAction(unit, ACTION_HUNT);
			unit->o.seenByHouses = 0xFF;
		}
	}

	respawnAt = 0;
}

/**
 * Loop over all units, performing various of tasks.
 */
void GameLoop_Unit(void)
{
	PoolFindStruct find;
	bool tickMovement  = false;
	bool tickRotation  = false;
	bool tickBlinking  = false;
	bool tickMoveIndicator  = false;
	bool tickUnknown4  = false;
	bool tickScript    = false;
	bool tickUnknown5  = false;
	bool tickDeviation = false;

	Unit_SandwormRespawn();
	Unit_Sandworm_KeepQuiet();
	Unit_Sandworm_WakeUp();

	// replica Sandworm create Count the player harvestors on the map and equal them
	const int harvestor_count = Unit_CountUnits(g_playerHouseID, UNIT_HARVESTER);
	
	// Harvestor count is more than 3 smash the map with worms
	static int64_t s_nextHarvesterWorm = 0;
	static int64_t s_harvesterWormScenario = -1;

	if (s_harvesterWormScenario != g_tickScenarioStart) {
		s_harvesterWormScenario = g_tickScenarioStart;
		s_nextHarvesterWorm = 0;
	}

	if (g_replicaMode && harvestor_count > 3 && g_timerGame >= s_nextHarvesterWorm
			&& g_timerGame >= Unit_Sandworm_QuietUntil()) {
		/* Not those still waiting to be discovered. */
		const int worm_count = Unit_CountUnits(HOUSE_FREMEN, UNIT_SANDWORM) - Unit_Sandworm_CountAsleep();

		if (worm_count < harvestor_count) {
			Unit *unit = Unit_CreateWrapper(HOUSE_FREMEN, UNIT_SANDWORM, 0);

			/* Replica: at most one new worm every four to five minutes. */
			s_nextHarvesterWorm = g_timerGame + 60 * (240 + (Tools_Random_256() % 61));

			// Replica Sandworm default is hunt mode
			if (unit && unit->o.type == UNIT_SANDWORM) {
				unit->amount = 2;   /* Meals, as for the others. */
				Unit_Server_SetAction(unit, ACTION_HUNT);
				
				/* ENHANCEMENT -- Make sandworms visible to all houses so they can
				 * activate and perform actions even when spawned outside the player's view. */
				unit->o.seenByHouses = 0xFF;
			}
		}
	}

	if (g_tickUnitMovement <= g_timerGame) {
		tickMovement = true;
		g_tickUnitMovement = g_timerGame + 3;
	}

	if (g_tickUnitRotation <= g_timerGame) {
		tickRotation = true;
		g_tickUnitRotation = g_timerGame + Tools_AdjustToGameSpeed(4, 2, 8, true);
	}

	if (g_tickUnitBlinking <= g_timerGame) {
		tickBlinking = true;
		g_tickUnitBlinking = g_timerGame + Tools_AdjustToGameSpeed(6, 3, 12, true);
	}

	if (g_tickUnitMoveIndicator <= g_timerGame) {
		tickMoveIndicator = true;
		g_tickUnitMoveIndicator = g_timerGame + 5;
	}

	if (g_tickUnitUnknown4 <= g_timerGame) {
		tickUnknown4 = true;
		g_tickUnitUnknown4 = g_timerGame + 20;
	}

	if (g_tickUnitScript <= g_timerGame) {
		tickScript = true;
		g_tickUnitScript = g_timerGame + 5;
	}

	if (g_tickUnitUnknown5 <= g_timerGame) {
		tickUnknown5 = true;
		g_tickUnitUnknown5 = g_timerGame + 5;
	}

	if (g_tickUnitDeviation <= g_timerGame) {
		tickDeviation = true;
		g_tickUnitDeviation = g_timerGame + 60;
	}

	for (Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
			u != NULL;
			u = Unit_FindNext(&find)) {
		const UnitInfo *ui = &g_table_unitInfo[u->o.type];

		g_scriptCurrentObject    = &u->o;
		g_scriptCurrentStructure = NULL;
		g_scriptCurrentUnit      = u;
		g_scriptCurrentTeam      = NULL;

		if (u->o.flags.s.isNotOnMap) continue;

		/* Do not unveil new tiles for air units (ornithopters), but
		 * allow them to refresh previously scouted tiles for vision.
		 */
		if (enhancement_fog_of_war)
			Unit_RefreshFog(UNVEILCAUSE_UNIT_VISION, u, ui->flags.isGroundUnit);

		if (tickUnknown4 && u->targetAttack != 0 && ui->o.flags.hasTurret) {
			tile32 tile;

			tile = Tools_Index_GetTile(u->targetAttack);

			Unit_SetOrientation(u, Tile_GetDirection(u->o.position, tile), false, 1);
		}

		if (tickMovement) {
			Unit_MovementTick(u);

			if (g_replicaMode && u->o.type == UNIT_SANDWORM && u->o.flags.s.allocated) {
				Unit_Sandworm_CheckStuck(u);
				Unit_Sandworm_Think(u);
			}

			if (u->fireDelay != 0) {
				if (ui->movementType == MOVEMENT_WINGER && !ui->flags.isNormalUnit) {
					tile32 tile;

					tile = u->currentDestination;

					if (Tools_Index_GetType(u->targetAttack) == IT_UNIT && g_table_unitInfo[Tools_Index_GetUnit(u->targetAttack)->o.type].movementType == MOVEMENT_WINGER) {
						/* Replica: steer for where the aircraft will be, not where it is. */
						if (g_replicaMode)
							Airwing_AimBullet(u, false);
						else
							Unit_SetOrientation(u, Tile_GetDirection(u->o.position, Tools_Index_GetTile(u->targetAttack)), false, 0);
					} else {
						Unit_SetOrientation(u, Tile_GetDirection(u->o.position, tile), false, 0);
					}
				}

				u->fireDelay--;
			}
		}

		if (tickRotation) {
			Unit_Rotate(u, 0);
			if (ui->o.flags.hasTurret) Unit_Rotate(u, 1);
		}

		if (tickBlinking && u->blinkCounter != 0) {
			u->blinkCounter--;
			if ((u->blinkCounter % 2) != 0) {
				u->o.flags.s.isHighlighted = true;
			} else {
				u->o.flags.s.isHighlighted = false;
			}

			Unit_UpdateMap(2, u);
		}

		if (tickMoveIndicator && u->moveIndicatorCounter != 0) {
			u->moveIndicatorCounter--;
			if (u->moveIndicatorCounter > 0 && u->moveIndicatorCounter < 10) {
				u->showMoveIndicator = true;
			}
			else {
				u->showMoveIndicator = false;
			}
		}

		if (tickDeviation) Unit_Deviation_Decrease(u, 1);

		if (ui->movementType != MOVEMENT_WINGER && Object_GetByPackedTile(Tile_PackTile(u->o.position)) == NULL) Unit_UpdateMap(1, u);

		if (tickUnknown5) {
			if (u->timer == 0) {
				if ((ui->movementType == MOVEMENT_FOOT && u->speed != 0) || u->o.flags.s.isSmoking) {
					if (u->spriteOffset >= 0) {
						u->spriteOffset &= 0x3F;
						u->spriteOffset++;

						Unit_UpdateMap(2, u);

						u->timer = ui->animationSpeed / 5;
						if (u->o.flags.s.isSmoking) {
							u->timer = 3;
							if (u->spriteOffset > 32) {
								u->o.flags.s.isSmoking = false;
								u->spriteOffset = 0;
							}
						}
					}
				}

				if (u->o.type == UNIT_ORNITHOPTER && u->o.flags.s.allocated && u->spriteOffset >= 0) {
					u->spriteOffset &= 0x3F;
					u->spriteOffset++;

					Unit_UpdateMap(2, u);

					u->timer = 1;
				}

				if (u->o.type == UNIT_HARVESTER) {
					if (u->actionID == ACTION_HARVEST || u->o.flags.s.isSmoking) {
						u->spriteOffset &= 0x3F;
						u->spriteOffset++;

						Unit_UpdateMap(2, u);

						u->timer = 4;
					} else {
						if (u->spriteOffset != 0) {
							Unit_UpdateMap(2, u);

							u->spriteOffset = 0;
						}
					}
				}
			} else {
				u->timer--;
			}
		}

		/* The Sardaukar tithe frigate is flown by the tithe, not by a script. */
		/* Replica: a dying unit whose script was stopped (hidden in a carryall
		 * or a structure, say) would stay a wreck for ever.  Start dying again.
		 */
		if (u->actionID == ACTION_DIE && !Script_IsLoaded(&u->o.script)) {
			u->o.script.delay = 0;
			Script_Reset(&u->o.script, g_scriptUnit);
			u->o.script.variables[0] = ACTION_DIE;
			Script_Load(&u->o.script, u->o.type);
		}

		/* Replica: an AI unit stops attacking a worm that is no longer after one of its units. */
		if (tickScript && u->targetAttack != 0 && Tools_Index_GetType(u->targetAttack) == IT_UNIT) {
			const Unit *worm = Tools_Index_GetUnit(u->targetAttack);

			if (worm != NULL && worm->o.type == UNIT_SANDWORM
					&& !Unit_AI_MayAttackSandworm(Unit_GetHouseID(u), worm, false)) {
				if (u->targetMove == u->targetAttack) u->targetMove = 0;
				u->targetAttack = 0;
			}
		}

		if (tickScript && !Tithe_ControlsUnit(u)) {
			if (u->o.script.delay == 0) {
				if (Script_IsLoaded(&u->o.script)) {
					/* The scripts compare
					 *
					 *  u->o.script.variables[3] == g_playerHouseID to
					 *  Script_Unit_GetInfo(14) == Unit_GetHouseID(u)
					 *
					 * to determine if a unit is human controllable.
					 */
					const enum HouseType houseID = Unit_GetHouseID(u);
					u->o.script.variables[3]
						= House_IsHuman(houseID) ? houseID : HOUSE_INVALID;

					for (int opcodesLeft = SCRIPT_UNIT_OPCODES_PER_TICK + 2;
							opcodesLeft > 0 && u->o.script.delay == 0;
							opcodesLeft--) {
						if (!Script_Run(&u->o.script))
							break;
					}
				}
			} else {
				u->o.script.delay--;
			}
		}

		if (u->nextActionID == ACTION_INVALID) continue;
		if (Unit_IsMoving(u)) continue;

		Unit_Server_SetAction(u, u->nextActionID);
		u->nextActionID = ACTION_INVALID;
	}
}

/**
 * Get the HouseID of a unit. This is not always u->o.houseID, as a unit can be
 *  deviated by the Ordos.
 *
 * @param u Unit to get the HouseID of.
 * @return The HouseID of the unit, which might be deviated.
 */
uint8 Unit_GetHouseID(const Unit *u)
{
	if (u->deviated != 0) {
		/* ENHANCEMENT -- Deviated units always belong to Ordos, no matter who did the deviating. */
		if (enhancement_nonordos_deviation) return u->deviatedHouse;
		return HOUSE_ORDOS;
	}
	return u->o.houseID;
}

/**
 * Convert the name of a unit to the type value of that unit, or
 *  UNIT_INVALID if not found.
 */
uint8 Unit_StringToType(const char *name)
{
	uint8 type;
	if (name == NULL) return UNIT_INVALID;

	for (type = 0; type < UNIT_MAX; type++) {
		if (strcasecmp(g_table_unitInfo[type].o.name, name) == 0) return type;
	}

	/* ENHANCEMENT -- CHOAM and reinforcement typos: "Devistator", "Thopter" instead of Devastator, Ornithopter. */
	if (enhancement_fix_scenario_typos) {
		if (strcasecmp(name, "Thopter") == 0)
			return UNIT_ORNITHOPTER;

		if (strcasecmp(name, "Devistator") == 0)
			return UNIT_DEVASTATOR;
	}

	return UNIT_INVALID;
}

/**
 * Convert the name of an action to the type value of that action, or
 *  ACTION_INVALID if not found.
 */
uint8 Unit_ActionStringToType(const char *name)
{
	uint8 type;
	if (name == NULL) return ACTION_INVALID;

	for (type = 0; type < ACTION_MAX; type++) {
		if (strcasecmp(g_table_actionInfo[type].name, name) == 0) return type;
	}

	return ACTION_INVALID;
}

/**
 * Convert the name of a movement to the type value of that movement, or
 *  MOVEMENT_INVALID if not found.
 */
uint8 Unit_MovementStringToType(const char *name)
{
	uint8 type;
	if (name == NULL) return MOVEMENT_INVALID;

	for (type = 0; type < MOVEMENT_MAX; type++) {
		/* ENHANCEMENT -- AI team typos: "Track", "Wheel" instead of Tracked, Wheeled. */
		if (enhancement_fix_scenario_typos) {
			if (strncasecmp(g_table_movementTypeName[type], name, 5) == 0) return type;
		} else {
			if (strcasecmp(g_table_movementTypeName[type], name) == 0) return type;
		}
	}

	return MOVEMENT_INVALID;
}

/* Where each unit was when it was sent to a repair yard: a carryall takes it back there. */
static tile32 s_repairFrom[UNIT_INDEX_MAX];

/**
 * Create a new Unit.
 *
 * @param index The new index of the Unit, or UNIT_INDEX_INVALID to assign one.
 * @param typeID The type of the new Unit.
 * @param houseID The House of the new Unit.
 * @param position To where on the map this Unit should be transported, or TILE_INVALID for not on the map yet.
 * @param orientation Orientation of the Unit.
 * @return The new created Unit, or NULL if something failed.
 */
Unit *Unit_Create(uint16 index, uint8 typeID, uint8 houseID, tile32 position, int8 orientation)
{
	const UnitInfo *ui;
	Unit *u;

	if (houseID >= HOUSE_MAX) return NULL;
	if (typeID >= UNIT_MAX) return NULL;

	ui = &g_table_unitInfo[typeID];
	u = Unit_Allocate(index, typeID, houseID);
	if (u == NULL) return NULL;

	u->o.houseID = houseID;
	Patrol_Clear(u);

	if (u->o.index < UNIT_INDEX_MAX) {
		s_repairFrom[u->o.index].x = 0;
		s_repairFrom[u->o.index].y = 0;
	}

	Unit_SetOrientation(u, orientation, true, 0);
	Unit_SetOrientation(u, orientation, true, 1);

	Unit_SetSpeed(u, 0);
	u->speedRemainder = 0;

	u->lastPosition     = position;
	u->o.position       = position;
	u->o.hitpoints      = ui->o.hitpoints;
	u->currentDestination.x = 0;
	u->currentDestination.y = 0;
	u->originEncoded    = 0x0000;
	u->route[0]         = 0xFF;

	if (position.x != 0xFFFF || position.y != 0xFFFF) {
		u->originEncoded = Unit_FindClosestRefinery(u);
		u->targetLast    = position;
		u->targetPreLast = position;
	}

	u->o.linkedID    = 0xFF;
	u->o.script.delay = 0;
	u->actionID      = ACTION_GUARD;
	u->nextActionID  = ACTION_INVALID;
	u->fireDelay     = 0;
	u->distanceToDestination = 0x7FFF;
	u->targetMove    = 0x0000;
	u->amount        = 0;
	u->wobbleIndex   = 0;
	u->spriteOffset  = 0;
	u->blinkCounter  = 0;
	u->showMoveIndicator = 0;
	u->moveIndicatorCounter = 0;
	u->timer   = 0;

	Script_Reset(&u->o.script, g_scriptUnit);

	u->o.flags.s.allocated = true;

	if (ui->movementType == MOVEMENT_TRACKED) {
		if (Tools_Random_256() < g_table_houseInfo[houseID].degradingChance) {
			u->o.flags.s.degrades = true;
		}
	}

	if (ui->movementType == MOVEMENT_WINGER) {
		Unit_SetSpeed(u, 255);
	} else {
		if ((position.x != 0xFFFF || position.y != 0xFFFF) && Unit_IsTileOccupied(u)) {
			Unit_Free(u);
			return NULL;
		}
	}

	if ((position.x == 0xFFFF) && (position.y == 0xFFFF)) {
		u->o.flags.s.isNotOnMap = true;
		return u;
	}

	Unit_UpdateMap(1, u);

	Unit_Server_SetAction(u,
			House_IsHuman(houseID) ? ui->o.actionsPlayer[3] : UnitAI_OpeningAction(u, ui->actionAI));

	return u;
}

/**
 * Sets the action the given unit will execute.
 *
 * @param u The Unit to set the action for.
 * @param action The action.
 */
void
Unit_Server_SetAction(Unit *u, enum UnitActionType action)
{
	const ActionInfo *ai;

	if (u == NULL) return;
	if (u->actionID == ACTION_DESTRUCT || u->actionID == ACTION_DIE || action == ACTION_INVALID) return;
	
	/* Replica: sandworms are always on hunt, whatever the scenario or the
	 * insatiable sandworms option says (it used to turn ambush into area
	 * guard).
	 */
	if (g_replicaMode && u->o.type == UNIT_SANDWORM
			&& (action == ACTION_AMBUSH || action == ACTION_AREA_GUARD || action == ACTION_GUARD))
		action = ACTION_HUNT;

	/* ENHANCEMENT -- When sandworms are insatiable, change ambush to
	 * area guard to prevent eating too many units in quick succession.
	 */
	if (!g_replicaMode && enhancement_insatiable_sandworms && u->o.type == UNIT_SANDWORM && action == ACTION_AMBUSH)
		action = ACTION_AREA_GUARD;

	ai = &g_table_actionInfo[action];

	switch (ai->switchType) {
		case 0:
			if (Unit_IsMoving(u) && !Airwing_ActsAtOnce(u)) {
				u->nextActionID = action;
				return;
			}
			/* FALL-THROUGH */
		case 1:
			u->actionID = action;
			u->nextActionID = ACTION_INVALID;
			u->currentDestination.x = 0;
			u->currentDestination.y = 0;
			u->o.script.delay = 0;
			Script_Reset(&u->o.script, g_scriptUnit);
			u->o.script.variables[0] = action;
			Script_Load(&u->o.script, u->o.type);
			return;

		case 2:
			u->o.script.variables[0] = action;
			Script_LoadAsSubroutine(&u->o.script, u->o.type);
			return;

		default: return;
	}
}

/**
 * Adds the specified unit to the specified team.
 *
 * @param u The unit to add to the team.
 * @param t The team to add the unit to.
 * @return Amount of space left in the team.
 */
uint16 Unit_AddToTeam(Unit *u, Team *t)
{
	if (t == NULL || u == NULL) return 0;

	u->team = t->index + 1;
	t->members++;

	return t->maxMembers - t->members;
}

/**
 * Removes the specified unit from its team.
 *
 * @param u The unit to remove from the team it is in.
 * @return Amount of space left in the team.
 */
uint16 Unit_RemoveFromTeam(Unit *u)
{
	Team *t;

	if (u == NULL) return 0;
	if (u->team == 0) return 0;

	t = Team_Get_ByIndex(u->team - 1);

	t->members--;
	u->team = 0;

	return t->maxMembers - t->members;
}

/**
 * Gets the team of the given unit.
 *
 * @param u The unit to get the team of.
 * @return The team.
 */
Team *Unit_GetTeam(Unit *u)
{
	if (u == NULL) return NULL;
	if (u->team == 0) return NULL;
	return Team_Get_ByIndex(u->team - 1);
}

/**
 * ?? Sorts unit array and count enemy/allied units.
 */
void Unit_Sort(void)
{
	PoolFindStruct find;
	House *h;

	h = g_playerHouse;
	h->unitCountEnemy = 0;
	h->unitCountAllied = 0;

	for (uint16 i = 0; i < g_unitFindCount - 1; i++) {
		Unit *u1;
		Unit *u2;
		uint16 y1;
		uint16 y2;

		u1 = g_unitFindArray[i];
		u2 = g_unitFindArray[i + 1];
		y1 = u1->o.position.y;
		y2 = u2->o.position.y;
		if (g_table_unitInfo[u1->o.type].movementType == MOVEMENT_FOOT) y1 -= 0x100;
		if (g_table_unitInfo[u2->o.type].movementType == MOVEMENT_FOOT) y2 -= 0x100;

		if ((int16)y1 > (int16)y2) {
			g_unitFindArray[i] = u2;
			g_unitFindArray[i + 1] = u1;
		}
	}

	for (const Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
			u != NULL;
			u = Unit_FindNext(&find)) {
		if ((u->o.seenByHouses & (1 << g_playerHouseID)) != 0 && !u->o.flags.s.isNotOnMap) {
			if (House_AreAllied(u->o.houseID, g_playerHouseID)) {
				h->unitCountAllied++;
			} else {
				h->unitCountEnemy++;
			}
		}
	}
}

/**
 * Get the unit on the given packed tile.
 *
 * @param packed The packed tile to get the unit from.
 * @return The unit.
 */
Unit *Unit_Get_ByPackedTile(uint16 packed)
{
	Tile *tile;

	if (Tile_IsOutOfMap(packed)) return NULL;

	tile = &g_map[packed];
	if (!tile->hasUnit) return NULL;
	return Unit_Get_ByIndex(tile->index - 1);
}

/**
 * Determines whether a move order into the given structure is OK for
 * a particular unit.
 *
 * It handles orders to invade enemy buildings as well as going into
 * a friendly structure (e.g. refinery, repair facility).
 *
 * @param unit The Unit to operate on.
 * @param s The Structure to operate on.
 * @return
 * 0 - invalid movement
 * 1 - valid movement, will try to get close to the structure
 * 2 - valid movement, will attempt to damage/conquer the structure
 */
uint16 Unit_IsValidMovementIntoStructure(Unit *unit, Structure *s)
{
	const StructureInfo *si;
	const UnitInfo *ui;
	uint16 unitEnc;
	uint16 structEnc;

	if (unit == NULL || s == NULL) return 0;

	si = &g_table_structureInfo[s->o.type];
	ui = &g_table_unitInfo[unit->o.type];

	unitEnc = Tools_Index_Encode(unit->o.index, IT_UNIT);
	structEnc = Tools_Index_Encode(s->o.index, IT_STRUCTURE);

	/* Movement into structure of other owner. */
	if (Unit_GetHouseID(unit) != s->o.houseID) {
		/* Saboteur can always enter houses */
		if (unit->o.type == UNIT_SABOTEUR && unit->targetMove == structEnc) return 2;
		/* Entering houses is only possible for foot-units and if the structure is conquerable.
		 * Everyone else can only move close to the building. */
		if (ui->movementType == MOVEMENT_FOOT && si->o.flags.conquerable) {
			/* ENHANCEMENT -- due to the low weapon range, soldiers tend to capture structures when ordered to attack. */
			if (enhancement_fix_firing_logic && (unit->actionID == ACTION_ATTACK))
				return 1;

			return unit->targetMove == structEnc ? 2 : 1;
		}
		return 0;
	}

	/* Prevent movement if target structure does not accept the unit type. */
	if ((si->enterFilter & (1 << unit->o.type)) == 0) return 0;

	/* TODO -- Not sure. */
	if (s->o.script.variables[4] == unitEnc) return 2;

	/* Enter only if structure not linked to any other unit already. */
	return s->o.linkedID == 0xFF ? 1 : 0;
}

/**
 * Sets the destination for the given unit.
 *
 * @param u The unit to set the destination for.
 * @param destination The destination (encoded index).
 */
/* Replica: launchers can't fire at carryalls. */
static bool
Unit_LeavesAlone(const Unit *unit, const Unit *target)
{
	return g_replicaMode && target != NULL && unit->o.type == UNIT_LAUNCHER && target->o.type == UNIT_CARRYALL;
}

void Unit_SetDestination(Unit *u, uint16 destination)
{
	Structure *s;

	if (u == NULL) return;

	if (AI_IsBrutalAI(u->o.houseID)) {
		/* For brutal AI, consider joining (or forming) a squad and
		 * using the squad's destination instead.
		 */
		destination = UnitAI_GetSquadDestination(u, destination);
	}

	if (!Tools_Index_IsValid(destination)) return;
	if (u->targetMove == destination) return;

	if (Tools_Index_GetType(destination) == IT_TILE) {
		Unit *u2;
		uint16 packed;

		packed = Tools_Index_Decode(destination);

		u2 = Unit_Get_ByPackedTile(packed);
		if (u2 != NULL) {
			if (u != u2) destination = Tools_Index_Encode(u2->o.index, IT_UNIT);
		} else {
			s = Structure_Get_ByPackedTile(packed);
			if (s != NULL) destination = Tools_Index_Encode(s->o.index, IT_STRUCTURE);
		}
	}

	s = Tools_Index_GetStructure(destination);
	if (s != NULL && s->o.houseID == Unit_GetHouseID(u)) {
		if (Unit_IsValidMovementIntoStructure(u, s) == 1 || g_table_unitInfo[u->o.type].movementType == MOVEMENT_WINGER) {
			Object_Script_Variable4_Link(Tools_Index_Encode(u->o.index, IT_UNIT), destination);
		}
	}

	if (s != NULL && s->o.type == STRUCTURE_REPAIR && u->o.index < UNIT_INDEX_MAX)
		s_repairFrom[u->o.index] = u->o.position;

	u->targetMove = destination;
	u->route[0]   = 0xFF;
}

/**
 * Get the priority a target unit has for a given unit. The higher the value,
 *  the more serious it should look at the target.
 *
 * @param unit The unit looking at a target.
 * @param target The unit to look at.
 * @return The priority of the target.
 */
uint16 Unit_GetTargetUnitPriority(Unit *unit, Unit *target)
{
	const UnitInfo *targetInfo;
	const UnitInfo *unitInfo;
	uint16 distance;
	uint16 priority;

	if (unit == NULL || target == NULL) return 0;
	if (unit == target) return 0;

	if (!target->o.flags.s.allocated) return 0;
	if ((target->o.seenByHouses & (1 << Unit_GetHouseID(unit))) == 0) return 0;

	if (House_AreAllied(Unit_GetHouseID(unit), Unit_GetHouseID(target))) return 0;
	if (Unit_IsOffLimits(Unit_GetHouseID(unit), target) || Unit_LeavesAlone(unit, target)) return 0;

	unitInfo   = &g_table_unitInfo[unit->o.type];
	targetInfo = &g_table_unitInfo[target->o.type];

	if (!targetInfo->o.flags.priority) return 0;

	if (targetInfo->movementType == MOVEMENT_WINGER) {
		if (!unitInfo->o.flags.targetAir) return 0;

		/* SINGLE PLAYER -- Do not fire at the player's flying units
		 * that are currently in unscouted territory.  Presumably,
		 * this is so that the player won't lose flying units without
		 * knowing about it.
		 */
		if (g_host_type == HOSTTYPE_NONE) {
			if (target->o.houseID == g_playerHouseID
					&& !Map_IsPositionUnveiled(g_playerHouseID, Tile_PackTile(target->o.position))) {
				return 0;
			}
		}
	}

	if (!Map_IsValidPosition(Tile_PackTile(target->o.position))) return 0;

	distance = Tile_GetDistanceRoundedUp(unit->o.position, target->o.position);

	if (!Map_IsValidPosition(Tile_PackTile(unit->o.position))) {
		if (targetInfo->fireDistance >= distance) return 0;
	}

	priority = targetInfo->o.priorityTarget + targetInfo->o.priorityBuild;
	if (distance != 0) priority = (priority / distance) + 1;

	/* Replica: units that can shoot at aircraft (troopers) see first to one in range. */
	if (g_replicaMode && targetInfo->movementType == MOVEMENT_WINGER && distance <= unitInfo->fireDistance)
		priority *= 3;

	if (AI_IsBrutalAI(Unit_GetHouseID(unit))) {
		/* Make brutal AI prefer to attack its own deviated vehicles with light guns. */
		bool was_ally = House_AreAllied(Unit_GetHouseID(unit), target->o.houseID);

		if (was_ally) {
			if (g_table_unitInfo[unit->o.type].damage >= target->o.hitpoints) {
				return 0;
			} else if (g_table_unitInfo[unit->o.type].damage <= 10) {
				priority += 100;
			} else {
				priority = 1;
			}
		}
	}

	if (priority > 0x7D00) return 0x7D00;
	return priority;
}

/**
 * Finds the closest refinery a harvester can go to.
 *
 * @param unit The unit to find the closest refinery for.
 * @return 1 if unit->originEncoded was not 0, else 0.
 */
uint16 Unit_FindClosestRefinery(Unit *unit)
{
	uint16 res;
	const Structure *s = NULL;
	uint16 mind = 0;
	uint16 d;
	PoolFindStruct find;

	res = (unit->originEncoded == 0) ? 0 : 1;

	if (unit->o.type != UNIT_HARVESTER) {
		unit->originEncoded = Tools_Index_Encode(Tile_PackTile(unit->o.position), IT_TILE);
		return res;
	}

	/* Find non-busy refinery. */
	for (const Structure *s2 = Structure_FindFirst(&find, Unit_GetHouseID(unit), STRUCTURE_REFINERY);
			s2 != NULL;
			s2 = Structure_FindNext(&find)) {
		if (s2->state != STRUCTURE_STATE_BUSY) continue;
		d = Tile_GetDistance(unit->o.position, s2->o.position);
		if (mind != 0 && d >= mind) continue;
		mind = d;
		s = s2;
	}

	/* Find busy refinery. */
	if (s == NULL) {
		for (const Structure *s2 = Structure_FindFirst(&find, Unit_GetHouseID(unit), STRUCTURE_REFINERY);
				s2 != NULL;
				s2 = Structure_FindNext(&find)) {
			d = Tile_GetDistance(unit->o.position, s2->o.position);
			if (mind != 0 && d >= mind) continue;
			mind = d;
			s = s2;
		}
	}

	if (s != NULL) unit->originEncoded = Tools_Index_Encode(s->o.index, IT_STRUCTURE);

	return res;
}

/**
 * Sets the position of the given unit.
 *
 * @param u The Unit to set the position for.
 * @position The position.
 * @return True if and only if the position changed.
 */
bool Unit_SetPosition(Unit *u, tile32 position)
{
	const UnitInfo *ui;

	if (u == NULL) return false;

	ui = &g_table_unitInfo[u->o.type];
	u->o.flags.s.isNotOnMap = false;

	u->o.position = Tile_Center(position);

	if (u->originEncoded == 0) Unit_FindClosestRefinery(u);

	u->o.script.variables[4] = 0;

	if (Unit_IsTileOccupied(u)) {
		u->o.flags.s.isNotOnMap = true;
		return false;
	}

	u->currentDestination.x = 0;
	u->currentDestination.y = 0;
	u->targetMove = 0;
	u->targetAttack = 0;

	if (Map_IsUnveiledToHouse(g_playerHouseID, Tile_PackTile(u->o.position))) {
		/* A new unit being delivered fresh from the factory; force a seenByHouses
		 *  update and add it to the statistics etc. */
		u->o.seenByHouses &= ~(1 << u->o.houseID);
		Unit_HouseUnitCount_Add(u, g_playerHouseID);
	}

	if (!House_IsHuman(u->o.houseID)
			|| u->o.type == UNIT_HARVESTER
			|| u->o.type == UNIT_SABOTEUR) {
		Unit_Server_SetAction(u, UnitAI_OpeningAction(u, ui->actionAI));
	} else {
		Unit_Server_SetAction(u, ui->o.actionsPlayer[3]);
	}

	u->spriteOffset = 0;

	Unit_UpdateMap(1, u);

	return true;
}

/**
 * Remove the Unit from the game, doing all required administration for it, like
 *  deselecting it, remove it from the radar count, stopping scripts, ..
 *
 * @param u The Unit to remove.
 */
void Unit_Remove(Unit *u)
{
	if (u == NULL) return;

	u->o.flags.s.allocated = true;
	Unit_UntargetMe(u);

	Unit_Unselect(u);

	u->o.flags.s.bulletIsBig = true;
	Unit_UpdateMap(0, u);

	Unit_HouseUnitCount_Remove(u);

	Script_Reset(&u->o.script, g_scriptUnit);

	Unit_Free(u);
}

/**
 * Replica: whether a house may attack a sandworm.  The player always may.  An
 * AI house only when the worm is after one of its units, or with a turret
 * (which only shoots at what is in range); the Atreides AI never, as they
 * revere the worms.
 *
 * @param houseID The house that would attack.
 * @param worm The sandworm.
 * @param turret True if a turret would do the shooting.
 * @return True if it may attack the worm.
 */
bool Unit_AI_MayAttackSandworm(enum HouseType houseID, const Unit *worm, bool turret)
{
	if (!g_replicaMode || House_IsHuman(houseID)) return true;
	if (houseID == HOUSE_ATREIDES) return false;
	if (turret) return true;

	const Unit *prey = Tools_Index_GetUnit(worm->targetAttack);

	return prey != NULL && Unit_GetHouseID(prey) == houseID;
}

/**
 * Gets the best target unit for the given unit.
 *
 * @param u The Unit to get the best target for.
 * @param mode How to determine the best target.
 * @return The best target or NULL if none found.
 */
Unit *Unit_FindBestTargetUnit(Unit *u, uint16 mode)
{
	tile32 position;
	uint16 distance;
	PoolFindStruct find;
	Unit *best = NULL;
	uint16 bestPriority = 0;

	if (u == NULL) return NULL;

	position = u->o.position;
	if (u->originEncoded == 0) {
		u->originEncoded = Tools_Index_Encode(Tile_PackTile(position), IT_TILE);
	} else {
		position = Tools_Index_GetTile(u->originEncoded);
	}

	distance = g_table_unitInfo[u->o.type].fireDistance << 8;
	if (mode == 2) distance <<= 1;

	for (Unit *target = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
			target != NULL;
			target = Unit_FindNext(&find)) {
		
		// Replica AI only attacks a sandworm that is after one of its units (never the Atreides)
		if (target->o.type == UNIT_SANDWORM && !Unit_AI_MayAttackSandworm(Unit_GetHouseID(u), target, false)) {
			continue;
		}

		if (mode != 0 && mode != 4) {
			if (mode == 1) {
				if (Tile_GetDistance(u->o.position, target->o.position) > distance) continue;
			}
			if (mode == 2) {
				if (Tile_GetDistance(position, target->o.position) > distance) continue;
			}
		}

		const uint16 priority = Unit_GetTargetUnitPriority(u, target);
		if ((int16)priority > (int16)bestPriority) {
			best = target;
			bestPriority = priority;
		}
	}

	if (bestPriority == 0) return NULL;

	return best;
}

/**
 * Get the priority for a target. Various of things have influence on this score,
 *  most noticeable the movementType of the target, his distance to you, and
 *  if he is moving/firing.
 * @note It only considers units on sand.
 *
 * @param unit The Unit that is requesting the score.
 * @param target The Unit that is being targeted.
 * @return The priority of the target.
 */
static uint16 Unit_Sandworm_GetTargetPriority(Unit *unit, Unit *target)
{
	uint16 res;
	uint16 distance;

	if (unit == NULL || target == NULL) return 0;

	const uint16 packed = Tile_PackTile(target->o.position);
	if (!g_table_landscapeInfo[Map_GetLandscapeType(packed)].isSand)
		return 0;


	/* SINGLE PLAYER -- Sandworms will only target units in scouted
	 * territory.  Presumably this was done to prevent sandworms
	 * attacking stationary CPU units, and out-of-sight worm attacks.
	 */

	// REPLICA Allow the sandworms to do whatever they want
	if (!g_replicaMode && g_host_type == HOSTTYPE_NONE) {
		if (!Map_IsPositionUnveiled(g_playerHouseID, packed))
			return 0;
	}

	switch(g_table_unitInfo[target->o.type].movementType) {
		case MOVEMENT_FOOT:      res = 0x64;   break;
		case MOVEMENT_TRACKED:   res = 0x3E8;  break;
		case MOVEMENT_HARVESTER: res = 0x3E8;  break;
		case MOVEMENT_WHEELED:   res = 0x1388; break;
		default:                 res = 0;      break;
	}

	if (target->speed != 0 || target->fireDelay != 0) res *= 4;

	distance = Tile_GetDistanceRoundedUp(unit->o.position, target->o.position);

	if (distance != 0 && res != 0) res /= distance;
	if (distance < 2) res *= 2;

	return res;
}

/**
 * Sandworms go for the player's harvesters when there are too many of them.
 *
 * @param target If not NULL, receives the harvester to target.
 * @return True if the player has more than 3 harvesters.
 */
bool Unit_SandwormsHuntHarvesters(Unit **target)
{
	PoolFindStruct find;
	uint16 count = 0;
	Unit *lastUnit = NULL;

	if (!g_replicaMode)
		return false;

	/* Replica: every harvester counts, also those unloading in a refinery or
	 * being carried, which the search skips.  Without them the count kept dropping
	 * back to 3 while one was unloading, and the worms never got going.  Only one
	 * on the map can be the target.
	 */
	g_validateStrictIfZero++;
	for (Unit *u = Unit_FindFirst(&find, g_playerHouseID, UNIT_HARVESTER);
			u != NULL;
			u = Unit_FindNext(&find)) {
		if (Unit_GetHouseID(u) != g_playerHouseID)
			continue;

		count++;
		if (!u->o.flags.s.isNotOnMap)
			lastUnit = u;
	}
	g_validateStrictIfZero--;

	if (count <= 3)
		return false;

	if (target != NULL) *target = lastUnit;
	return true;
}

/**
 * Find the best target, based on the score. Only considers units on sand.
 *
 * @param unit The unit to search a target for.
 * @return A target Unit, or NULL if none is found.
 */
Unit *Unit_Sandworm_FindBestTarget(Unit *unit)
{
	return Unit_Sandworm_FindTarget(unit, false);
}

/* Replica: the stretch of sand (see Unit_Sandworm_UpdateRegions) at a place, or 0. */
static uint16
Unit_Sandworm_RegionAt(tile32 position)
{
	Unit_Sandworm_UpdateRegions();
	return s_wormRegion[Tile_PackTile(position)];
}

/* The stretch of sand a worm is on.  At the edge of the rock it can be just off it. */
static uint16
Unit_Sandworm_RegionOf(const Unit *worm)
{
	uint16 region = Unit_Sandworm_RegionAt(worm->o.position);
	const int x = Tile_GetPosX(worm->o.position), y = Tile_GetPosY(worm->o.position);

	for (int r = 1; r <= 2 && region == 0; r++) {
		for (int dy = -r; dy <= r && region == 0; dy++) {
			for (int dx = -r; dx <= r && region == 0; dx++) {
				if (0 <= x + dx && x + dx < 64 && 0 <= y + dy && y + dy < 64)
					region = s_wormRegion[Tile_PackXY(x + dx, y + dy)];
			}
		}
	}

	return region;
}

/* A target the worm could get at: a unit on the map, on the same stretch of
 * sand as the worm.
 */
static bool
Unit_Sandworm_CanReachUnit(const Unit *worm, const Unit *target)
{
	if (target->o.flags.s.isNotOnMap)
		return false;

	const uint16 region = Unit_Sandworm_RegionAt(target->o.position);

	return region != 0 && region == Unit_Sandworm_RegionOf(worm);
}

/* Whether a human player has explored the ground a unit is on, also when the
 * fog of war is back over it.  (Not seenByHouses: worms are Fremen, whose
 * allies see what a worm is next to.)
 */
static bool
Unit_IsOnExploredGround(const Unit *unit)
{
	const uint16 packed = Tile_PackTile(unit->o.position);

	for (enum HouseType h = HOUSE_HARKONNEN; h < HOUSE_MAX; h++) {
		if (!House_Get_ByIndex(h)->flags.used || !House_IsHuman(h))
			continue;

		if (Map_IsUnveiledToHouse(h, packed))
			return true;
	}

	return false;
}

/* Replica: an AI unit standing guard that no human player has discovered yet.
 * Worms leave those alone, or the guards of a base are gone before it is found.
 */
static bool
Unit_Sandworm_IsHiddenGuard(const Unit *target)
{
	if (!g_replicaMode || House_IsHuman(Unit_GetHouseID(target)))
		return false;

	if (target->actionID != ACTION_GUARD && target->actionID != ACTION_AREA_GUARD
			&& target->actionID != ACTION_AMBUSH && target->actionID != ACTION_STOP)
		return false;

	return !Unit_IsOnExploredGround(target);
}

/**
 * Replica: whether a worm would go for this unit: one on the map, on sand the
 * worm can get to, and not one of those worms leave alone (keep in step with
 * Unit_Sandworm_FindTarget below).
 *
 * @param worm The sandworm.
 * @param target The unit.
 * @return True if the worm could eat it.
 */
bool
Unit_Sandworm_CouldEat(Unit *worm, Unit *target)
{
	if (worm == NULL || target == NULL || target == worm) return false;
	if (target->o.flags.s.isNotOnMap || Unit_Sandworm_IsIgnored(worm, target)) return false;
	if (!Unit_Sandworm_CanReachUnit(worm, target)) return false;

	if (Unit_GetHouseID(target) != g_playerHouseID
			&& (target->actionID == ACTION_AREA_GUARD || target->o.type == UNIT_HARVESTER))
		return false;

	if (Unit_Sandworm_IsHiddenGuard(target))
		return false;

	/* On sand, and something a worm eats (not an aircraft, say). */
	return Unit_Sandworm_GetTargetPriority(worm, target) != 0;
}

static Unit *
Unit_Sandworm_FindTarget(Unit *unit, bool anyRegion)
{
	Unit *best = NULL;
	PoolFindStruct find;
	uint16 bestPriority = 0;

	if (unit == NULL) return NULL;

	// Replica If the player has too many harvesters, target them as highest priority
	// (skipping any this worm has given up on because it can't reach them)
	// Only harvesters that are on the map and on sand can be reached (a harvester in
	// a refinery or a carryall has no position), and the nearest is the best.
	if (Unit_SandwormsHuntHarvesters(NULL)) {
		Unit *bestHarvester = NULL;
		uint16 bestHarvesterPriority = 0;

		for (Unit *u = Unit_FindFirst(&find, g_playerHouseID, UNIT_HARVESTER);
				u != NULL;
				u = Unit_FindNext(&find)) {
			if (u->o.flags.s.isNotOnMap || Unit_Sandworm_IsIgnored(unit, u)) continue;
			if (!anyRegion && !Unit_Sandworm_CanReachUnit(unit, u)) continue;

			const uint16 priority = Unit_Sandworm_GetTargetPriority(unit, u);

			if (priority >= bestHarvesterPriority && priority != 0) {
				bestHarvester = u;
				bestHarvesterPriority = priority;
			}
		}

		if (bestHarvester != NULL) return bestHarvester;
	}

	for (Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
			u != NULL;
			u = Unit_FindNext(&find)) {

		if (g_replicaMode) {
		// Replica units that are not on the map (in a refinery, a carryall, ...) can't be eaten
		if (u->o.flags.s.isNotOnMap) continue;

		// Replica skip targets this worm can't reach
		if (Unit_Sandworm_IsIgnored(unit, u)) continue;

		// Replica only units on sand the worm can get to
		if (!anyRegion && !Unit_Sandworm_CanReachUnit(unit, u)) continue;

		// Replica dont attack AI things that are area guarding
		if (u->actionID == ACTION_AREA_GUARD && Unit_GetHouseID(u) != g_playerHouseID) continue;
		// Replica dont attack AI guards the player has not discovered yet
		if (Unit_Sandworm_IsHiddenGuard(u)) continue;
	    // Replica dont attack ai controlled harvesters because they are shiny and nice :)
		if (Unit_GetHouseID(u) != g_playerHouseID && u->o.type == UNIT_HARVESTER) continue;
		}

		const uint16 priority = Unit_Sandworm_GetTargetPriority(unit, u);

		if (priority >= bestPriority) {
			best = u;
			bestPriority = priority;
		}
	}

	if (bestPriority == 0) return NULL;

	return best;
}

/* Replica: a worm with nothing it can get at on its own sand dives for forty
 * seconds, and comes up again on the sand of something it can eat.  With
 * nothing to eat anywhere, it wanders about.
 */
#define SANDWORM_IDLE_TICKS 120         /* Two seconds without a target before it decides. */
#define SANDWORM_LEAVE_SECONDS 60       /* This long with nothing on its own sand before it goes to look elsewhere. */
#define SANDWORM_SLEEP_SECONDS 40
#define SANDWORM_WANDER_RADIUS 8

static void
Unit_Sandworm_DropTarget(Unit *worm)
{
	worm->targetAttack = 0;
	worm->targetMove = 0;
	worm->route[0] = 0xFF;
	worm->currentDestination.x = 0;
	worm->currentDestination.y = 0;
}

/* A random sand tile of the given region, between minDist and maxDist tiles
 * from the centre and without a unit on it, or 0.
 */
static uint16
Unit_Sandworm_FindTileInRegion(uint16 region, uint16 centre, int minDist, int maxDist)
{
	const int cx = Tile_GetPackedX(centre);
	const int cy = Tile_GetPackedY(centre);
	uint16 found = 0;
	int candidates = 0;

	Unit_Sandworm_UpdateRegions();

	for (int y = cy - maxDist; y <= cy + maxDist; y++) {
		for (int x = cx - maxDist; x <= cx + maxDist; x++) {
			if (!Map_InRangeX(x) || !Map_InRangeY(y))
				continue;

			if (max(abs(x - cx), abs(y - cy)) < minDist)
				continue;

			const uint16 packed = Tile_PackXY(x, y);

			/* Only sand on the map, and none with a unit on it. */
			if (s_wormRegion[packed] != region || !Map_IsValidPosition(packed)
					|| !g_table_landscapeInfo[Map_GetLandscapeType(packed)].isSand
					|| Unit_Get_ByPackedTile(packed) != NULL)
				continue;

			/* Pick one of them evenly, as they are found. */
			candidates++;
			if ((Tools_Random_256() * candidates) / 256 == 0)
				found = packed;
		}
	}

	return found;
}

/* Under the sand; the caller sets when it comes up again (sleepUntil). */
static void
Unit_Sandworm_Dive(Unit *worm)
{
	SandwormProgress *p = &s_wormProgress[worm->o.index];

	Unit_UpdateMap(0, worm);
	Unit_Sandworm_DropTarget(worm);
	Unit_SetSpeed(worm, 0);
	worm->o.flags.s.isNotOnMap = true;

	/* Out of sight under the sand: nothing can go on attacking it. */
	Unit_UntargetMe(worm);
	Unit_Unselect(worm);

	p->idleSince = 0;
	p->wandering = false;
}

/* Whether the player sees the worm on the screen. */
static bool
Unit_Sandworm_IsWatched(const Unit *worm)
{
	int x, y;

	return g_mapVisible[Tile_PackTile(worm->o.position)].fogOverlayBits != 0xF
		&& Map_IsPositionInViewport(worm->o.position, &x, &y);
}

static void
Unit_Sandworm_Think(Unit *worm)
{
	SandwormProgress *p = &s_wormProgress[worm->o.index];

	if (worm->actionID == ACTION_DIE || worm->actionID == ACTION_DESTRUCT)
		return;

	/* A target that has left the worm's sand, or is an unseen guard now, is dropped at once. */
	if (worm->targetAttack != 0 && !(p->wandering && worm->targetAttack == p->wanderTarget)) {
		const Unit *target = Tools_Index_GetUnit(worm->targetAttack);

		if (target == NULL || (Unit_Sandworm_CanReachUnit(worm, target) && !Unit_Sandworm_IsHiddenGuard(target))) {
			p->idleSince = 0;
			return;
		}

		Unit_Sandworm_DropTarget(worm);
		Unit_Server_SetAction(worm, ACTION_HUNT);
	}

	/* Something on its own sand, or a thumper it can hear: the script will go for it. */
	if (Unit_Sandworm_FindTarget(worm, false) != NULL || Thumper_WormTarget(worm) != 0) {
		p->idleSince = 0;

		/* Not wandering off instead. */
		if (p->wandering) {
			p->wandering = false;
			Unit_Sandworm_DropTarget(worm);
			Unit_Server_SetAction(worm, ACTION_HUNT);
		}
		return;
	}

	if (p->idleSince == 0 || p->idleSince > g_timerGame) {
		p->idleSince = g_timerGame;
		return;
	}

	if (g_timerGame - p->idleSince < SANDWORM_IDLE_TICKS)
		return;

	/* Something to eat on other sand: dive, and come up there.  Only after a while, as its
	 * prey may just have driven onto rock or concrete, and never before the player's eyes.
	 */
	if (g_timerGame - p->idleSince >= Tools_AdjustToGameSpeed(60 * SANDWORM_LEAVE_SECONDS, 1, 0xFFFF, true)
			&& !Unit_Sandworm_IsWatched(worm) && Unit_Sandworm_FindTarget(worm, true) != NULL) {
		Unit_Sandworm_Dive(worm);
		p->sleepUntil = g_timerGame + Tools_AdjustToGameSpeed(60 * SANDWORM_SLEEP_SECONDS, 1, 0xFFFF, true);
		if (p->sleepUntil == 0) p->sleepUntil = 1;
		return;
	}

	/* Until then: wander about its own sand. */
	if (g_timerGame < p->nextWander)
		return;

	const uint16 region = Unit_Sandworm_RegionOf(worm);
	uint16 packed = Unit_Sandworm_FindTileInRegion(region, Tile_PackTile(worm->o.position), 3, SANDWORM_WANDER_RADIUS);

	if (packed == 0)
		packed = Unit_Sandworm_FindTileInRegion(region, Tile_PackTile(worm->o.position), 1, 2);

	p->nextWander = g_timerGame + 60 * 12 + 2 * Tools_Random_256();

	if (region != 0 && packed != 0) {
		/* Its script only moves it to a target: it gets this one from Unit_Sandworm_WanderTarget. */
		if (p->wandering)
			Unit_Sandworm_DropTarget(worm);
		p->wanderTarget = Tools_Index_Encode(packed, IT_TILE);
		p->wandering = true;
	}
}

/* Where a worm with nothing to go for wanders to, an encoded tile, or 0. */
uint16
Unit_Sandworm_WanderTarget(const Unit *worm)
{
	const SandwormProgress *p = &s_wormProgress[worm->o.index];

	if (!g_replicaMode || !p->wandering
			|| Tile_GetDistance(worm->o.position, Tools_Index_GetTile(p->wanderTarget)) < 256)
		return 0;

	return p->wanderTarget;
}

/* A worm is being carried if a carryall holds it. */
static bool
Unit_Sandworm_IsCarried(const Unit *worm)
{
	PoolFindStruct find;

	for (const Unit *c = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_CARRYALL); c != NULL; c = Unit_FindNext(&find)) {
		if (c->o.flags.s.inTransport && c->o.linkedID == (worm->o.index & 0xFF))
			return true;
	}

	return false;
}

/* Replica: no worms for the first two minutes of a mission, to give the player
 * time to settle.  They wait under the sand where the mission put them.
 */
#define SANDWORM_QUIET_SECONDS 120

static int64_t
Unit_Sandworm_QuietUntil(void)
{
	/* The tests bring their own worms, and need them at once. */
	if (!g_replicaMode || g_debugTestWorm || g_debugTestThumper)
		return 0;

	return g_tickScenarioStart + 60 * SANDWORM_QUIET_SECONDS;
}

/* The worms still waiting to be discovered. */
static int
Unit_Sandworm_CountAsleep(void)
{
	PoolFindStruct find;
	int count = 0;

	g_validateStrictIfZero++;
	for (const Unit *worm = Unit_FindFirst(&find, HOUSE_FREMEN, UNIT_SANDWORM); worm != NULL; worm = Unit_FindNext(&find)) {
		if (worm->awaitsDiscovery) count++;
	}
	g_validateStrictIfZero--;

	return count;
}

/* Replica: once the player has two harvesters, the worms that nobody has discovered wake up all
 * the same.  Otherwise they would never do anything.
 */
#define SANDWORM_ROUSE_HARVESTERS 2
#define SANDWORM_ROUSE_SECONDS 300       /* The next one comes after this to twice this. */

static void
Unit_Sandworm_RouseOne(void)
{
	static int64_t s_game = -1, s_next = 0;

	Unit *asleep[16];
	int num = 0;
	bool anyAwake = false;
	PoolFindStruct find;

	if (s_game == g_tickScenarioStart
			&& (g_timerGame < s_next || Unit_CountUnits(g_playerHouseID, UNIT_HARVESTER) < SANDWORM_ROUSE_HARVESTERS))
		return;

	g_validateStrictIfZero++;
	for (Unit *worm = Unit_FindFirst(&find, HOUSE_FREMEN, UNIT_SANDWORM); worm != NULL; worm = Unit_FindNext(&find)) {
		if (!worm->awaitsDiscovery)
			anyAwake = true;
		else if (num < 16)
			asleep[num++] = worm;
	}
	g_validateStrictIfZero--;

	const int64_t wait = 60 * (SANDWORM_ROUSE_SECONDS + SANDWORM_ROUSE_SECONDS * Tools_Random_256() / 255);

	/* Another game, begun or loaded: with one awake already the next has to wait. */
	if (s_game != g_tickScenarioStart) {
		s_game = g_tickScenarioStart;
		s_next = anyAwake ? g_timerGame + wait : 0;
		return;
	}

	if (num == 0)
		return;

	Unit *worm = asleep[Tools_Random_256() % num];

	worm->awaitsDiscovery = false;
	worm->o.seenByHouses = 0xFF;   /* Or it would do nothing out of the player's sight. */
	s_next = g_timerGame + wait;
}

/* Replica: keep worms under the sand: all of them at the start of a mission, and
 * those the map started with also until the ground they are in is explored, or
 * until Unit_Sandworm_RouseOne wakes them.
 */
static void
Unit_Sandworm_KeepQuiet(void)
{
	const int64_t until = Unit_Sandworm_QuietUntil();
	const bool quiet = (g_timerGame < until);
	PoolFindStruct find;

	/* Not in the tests, see Unit_Sandworm_QuietUntil. */
	if (until == 0)
		return;

	if (!quiet)
		Unit_Sandworm_RouseOne();

	g_validateStrictIfZero++;
	for (Unit *worm = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_SANDWORM); worm != NULL; worm = Unit_FindNext(&find)) {
		SandwormProgress *p = &s_wormProgress[worm->o.index];

		if (!quiet) {
			if (worm->awaitsDiscovery && Unit_IsOnExploredGround(worm))
				worm->awaitsDiscovery = false;

			if (!worm->awaitsDiscovery)
				continue;
		}

		if (!worm->o.flags.s.isNotOnMap) {
			g_validateStrictIfZero--;
			Unit_Sandworm_Dive(worm);
			g_validateStrictIfZero++;
		} else if (quiet && (p->sleepUntil != 0 || Unit_Sandworm_IsCarried(worm))) {
			continue;
		}

		/* Also one that was waiting when the game was saved.  One to be
		 * discovered is looked at again next time.
		 */
		p->sleepUntil = quiet ? until : g_timerGame + 1;
		p->opening = true;
	}
	g_validateStrictIfZero--;
}

static void
Unit_Sandworm_WakeUp(void)
{
	PoolFindStruct find;

	if (!g_replicaMode)
		return;

	g_validateStrictIfZero++;
	for (Unit *worm = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_SANDWORM); worm != NULL; worm = Unit_FindNext(&find)) {
		SandwormProgress *p = &s_wormProgress[worm->o.index];

		if (!worm->o.flags.s.isNotOnMap)
			continue;

		/* A worm that went under before a game was saved has lost its timer. */
		if (p->sleepUntil == 0) {
			if (Unit_Sandworm_IsCarried(worm))
				continue;
		} else if (g_timerGame < p->sleepUntil) {
			continue;
		}

		const Unit *target = Unit_Sandworm_FindTarget(worm, true);
		const uint16 dived = Tile_PackTile(worm->o.position);
		uint16 packed = 0;

		/* At the start of a mission it comes up where the mission put it. */
		if (target != NULL && !p->opening) {
			const uint16 region = Unit_Sandworm_RegionAt(target->o.position);
			const uint16 at = Tile_PackTile(target->o.position);

			packed = Unit_Sandworm_FindTileInRegion(region, at, 5, 9);
			if (packed == 0) packed = Unit_Sandworm_FindTileInRegion(region, at, 2, 16);
		}

		p->opening = false;

		/* Nothing (left) to go for: up where it went down, to wander. */
		if (packed == 0 && Map_IsValidPosition(dived) && Unit_Sandworm_Passable(dived))
			packed = dived;

		if (packed == 0) {
			p->sleepUntil = g_timerGame + 60;
			continue;
		}

		g_validateStrictIfZero--;
		const bool placed = Unit_SetPosition(worm, Tile_UnpackTile(packed));
		g_validateStrictIfZero++;

		if (!placed) {
			p->sleepUntil = g_timerGame + 60;
			continue;
		}

		p->sleepUntil = 0;
		p->idleSince = 0;
		p->wandering = false;
		p->packed = 0xFFFF;
		p->since = g_timerGame;
		worm->o.seenByHouses = 0xFF;
		Unit_Server_SetAction(worm, ACTION_HUNT);
	}
	g_validateStrictIfZero--;
}

/**
 * Initiate the first movement of a Unit when the pathfinder has found a route.
 *
 * @param unit The Unit to operate on.
 * @return True if movement was initiated (not blocked etc).
 */
bool Unit_StartMovement(Unit *unit)
{
	const UnitInfo *ui;
	int8 orientation;
	uint16 packed;
	uint16 type;
	tile32 position;
	uint16 speed;
	int16 score;

	if (unit == NULL) return false;

	ui = &g_table_unitInfo[unit->o.type];

	orientation = (int8)((unit->orientation[0].current + 16) & 0xE0);

	Unit_SetOrientation(unit, orientation, true, 0);
	Unit_SetOrientation(unit, orientation, false, 1);

	position = Tile_MoveByOrientation(unit->o.position, orientation);

	packed = Tile_PackTile(position);

	unit->distanceToDestination = 0x7FFF;

	score = Unit_GetTileEnterScore(unit, packed, orientation / 32);

	if (score > 255 || score == -1) return false;

	type = Map_GetLandscapeType(packed);
	if (type == LST_STRUCTURE) type = LST_CONCRETE_SLAB;

	speed = g_table_landscapeInfo[type].movementSpeed[ui->movementType];

	if (unit->o.type == UNIT_SABOTEUR && type == LST_WALL) speed = 255;

	/* Replica: Dune II stops the smoke here, on every tile.  It goes on until it has burnt out. */

	/* ENHANCEMENT -- the flag is never set to false in original Dune2; in result, once the wobbling starts, it never stops. */
	if (enhancement_fix_everlasting_unit_wobble) {
		unit->o.flags.s.isWobbling = g_table_landscapeInfo[type].letUnitWobble;
	} else {
		if (g_table_landscapeInfo[type].letUnitWobble) unit->o.flags.s.isWobbling = true;
	}

	if ((ui->o.hitpoints / 2) > unit->o.hitpoints && ui->movementType != MOVEMENT_WINGER) speed -= speed / 4;

	Unit_SetSpeed(unit, speed);

	if (ui->movementType != MOVEMENT_SLITHER) {
		tile32 positionOld;

		positionOld = unit->o.position;
		unit->o.position = position;

		Unit_UpdateMap(1, unit);

		unit->o.position = positionOld;
	}

	unit->currentDestination = position;

	Unit_Deviation_Decrease(unit, 10);

	return true;
}

/**
 * Set the target for the given unit.
 *
 * @param unit The Unit to set the target for.
 * @param encoded The encoded index of the target.
 */
void Unit_SetTarget(Unit *unit, uint16 encoded)
{
	if (unit == NULL || !Tools_Index_IsValid(encoded)) return;
	if (unit->targetAttack == encoded) return;

	if (Tools_Index_GetType(encoded) == IT_TILE) {
		uint16 packed;
		Unit *u;

		packed = Tools_Index_Decode(encoded);

		u = Unit_Get_ByPackedTile(packed);
		if (u != NULL) {
			encoded = Tools_Index_Encode(u->o.index, IT_UNIT);
		} else {
			Structure *s;

			s = Structure_Get_ByPackedTile(packed);
			if (s != NULL) {
				encoded = Tools_Index_Encode(s->o.index, IT_STRUCTURE);
			}
		}
	}

	if (Unit_IsOffLimits(Unit_GetHouseID(unit), Tools_Index_GetUnit(encoded))) return;
	if (Unit_LeavesAlone(unit, Tools_Index_GetUnit(encoded))) return;

	if (Tools_Index_Encode(unit->o.index, IT_UNIT) == encoded) {
		encoded = Tools_Index_Encode(Tile_PackTile(unit->o.position), IT_TILE);
	}

	unit->targetAttack = encoded;

	if (!g_table_unitInfo[unit->o.type].o.flags.hasTurret) {
		unit->targetMove = encoded;
		unit->route[0] = 0xFF;
	}
}

/**
 * Decrease deviation counter for the given unit.
 *
 * @param unit The Unit to decrease counter for.
 * @param amount The amount to decrease.
 * @return True if and only if the unit lost deviation.
 */
bool Unit_Deviation_Decrease(Unit *unit, uint16 amount)
{
	const UnitInfo *ui;

	if (unit == NULL || unit->deviated == 0) return false;

	ui = &g_table_unitInfo[unit->o.type];

	if (!ui->flags.isNormalUnit) return false;

	if (amount == 0) {
		amount = g_table_houseInfo[unit->o.houseID].toughness;
	}

	if (unit->deviated > amount) {
		unit->deviated -= amount;
		return false;
	}

	unit->deviated = 0;

	unit->o.flags.s.bulletIsBig = true;
	Unit_UpdateMap(2, unit);
	unit->o.flags.s.bulletIsBig = false;

	if (House_IsHuman(unit->o.houseID)) {
		Unit_Server_SetAction(unit, ui->o.actionsPlayer[3]);
	} else {
		Unit_Server_SetAction(unit, ui->actionAI);
	}

	Unit_UntargetMe(unit);
	unit->targetAttack = 0;
	unit->targetMove = 0;

	return true;
}

/**
 * Remove fog arount the given unit.
 *
 * @param unit The Unit to remove fog around.
 */
void
Unit_RefreshFog(enum TileUnveilCause cause, const Unit *unit, bool unveil)
{
	uint16 fogUncoverRadius;

	if (unit == NULL) return;
	if (unit->o.flags.s.isNotOnMap) return;
	if (unit->o.flags.s.inTransport) return;
	if ((unit->o.position.x == 0xFFFF && unit->o.position.y == 0xFFFF) || (unit->o.position.x == 0 && unit->o.position.y == 0)) return;

	fogUncoverRadius = Unit_GetFogUncoverRadius(unit->o.type, g_table_unitInfo[unit->o.type].o.fogUncoverRadius);
	if (fogUncoverRadius == 0) return;

	Tile_RefreshFogInRadius(House_GetAllies(Unit_GetHouseID(unit)), cause,
			unit->o.position, fogUncoverRadius, unveil);

	/* At night the headlights and flashlights show what is in their beam, well past what the
	 * unit sees around itself.
	 */
	{
		const UnitInfo *ui = &g_table_unitInfo[unit->o.type];

		if (DayNight_IsNight() && DayNight_VisionLimit() == 0 && ui->flags.isGroundUnit
				&& ui->flags.isNormalUnit && ui->movementType != MOVEMENT_WINGER) {
			const bool squad = (unit->o.type == UNIT_INFANTRY || unit->o.type == UNIT_TROOPERS);
			const int length = ((ui->movementType == MOVEMENT_FOOT && !squad) ? 2 : 3)
				+ (DayNight_RadarHelpsLights(Unit_GetHouseID(unit)) ? 1 : 0);
			const uint8 facing = (uint8)unit->orientation[0].current;

			for (int k = 2; k <= length; k++) {
				const tile32 spot = Tile_MoveByDirectionUnbounded(unit->o.position, facing, k * 256);

				if (Tile_IsValid(spot))
					Tile_RefreshFogInRadius(House_GetAllies(Unit_GetHouseID(unit)), cause, spot, 1, unveil);
			}
		}
	}
}

void
Unit_RemoveFog(enum TileUnveilCause cause, const Unit *unit)
{
	Unit_RefreshFog(cause, unit, true);
}

/**
 * Deviate the given unit.
 *
 * @param unit The Unit to deviate.
 * @param probability The probability for deviation to succeed.
 * @param houseID House controlling the deviator.
 * @return True if and only if the unit beacame deviated.
 */
bool Unit_Deviate(Unit *unit, uint16 probability, uint8 houseID)
{
	const UnitInfo *ui;

	if (unit == NULL) return false;

	ui = &g_table_unitInfo[unit->o.type];

	if (!ui->flags.isNormalUnit) return false;
	if (unit->deviated != 0) return false;
	if (ui->flags.isNotDeviatable) return false;

	if (probability == 0) {
		probability = g_table_houseInfo[unit->o.houseID].toughness;

		/* The gas hardly ever worked on the Sardaukar (10 in 256).  Now it does as often as on the Ordos and the Mercenaries. */
		if (g_replicaMode && unit->o.houseID == HOUSE_SARDAUKAR)
			probability = max(probability, 128);
	}

	if (!House_IsHuman(unit->o.houseID)) {
		probability -= probability / 8;
	}

	if (Tools_Random_256() >= probability) return false;

	if (!enhancement_nonordos_deviation)
		houseID = HOUSE_ORDOS;

	unit->deviated = 120;
	unit->deviatedHouse = houseID;

	Unit_UpdateMap(2, unit);

	if (House_IsHuman(houseID)) {
		/* Make brutal AI know about its own deviated units. */
		if (AI_IsBrutalAI(unit->o.houseID)) {
			unit->o.seenByHouses = 0xFF;
		}

		Unit_Server_SetAction(unit, ui->o.actionsPlayer[3]);
	} else {
		/* Make brutal AI destruct devastators if outcome is desirable. */
		if (AI_IsBrutalAI(houseID)
				&& UnitAI_ShouldDestructDevastator(unit)) {
			Unit_Server_SetAction(unit, ACTION_DESTRUCT);
		} else {
			Unit_Server_SetAction(unit, ui->actionAI);
		}
	}

	Unit_UntargetMe(unit);
	unit->targetAttack = 0;
	unit->targetMove = 0;

	return true;
}

/**
 * Moves the given unit.
 *
 * @param unit The Unit to move.
 * @param distance The maximum distance to pass through.
 * @return ??.
 */
bool Unit_Move(Unit *unit, uint16 distance)
{
	const UnitInfo *ui;
	uint16 d;
	uint16 packed;
	tile32 newPosition;
	bool ret;
	tile32 currentDestination;
	bool isSpiceBloom = false;
	bool isSpecialBloom = false;

	if (unit == NULL || !unit->o.flags.s.used) return false;

	ui = &g_table_unitInfo[unit->o.type];

	newPosition = Tile_MoveByDirection(unit->o.position, unit->orientation[0].current, distance);

	if ((newPosition.x == unit->o.position.x) && (newPosition.y == unit->o.position.y)) return false;

	if (!Tile_IsValid(newPosition)) {
		if (!ui->flags.mustStayInMap) {
			Unit_Remove(unit);
			return true;
		}

		if (unit->o.flags.s.byScenario && unit->o.linkedID == 0xFF && unit->o.script.variables[4] == 0) {
			Unit_Remove(unit);
			return true;
		}

		const int r = (Tools_Random_256() & 0xF);

		newPosition = unit->o.position;
		Unit_SetOrientation(unit, unit->orientation[0].current + r, false, 0);

		/* Due to a carryall's turning radius, it will sometimes not
		 * rotate even though the current orientation is not the
		 * target orientation.  This can cause carryalls on the edge
		 * of the map to get stuck.
		 */
		if ((unit->orientation[0].current != unit->orientation[0].target) &&
		    (unit->orientation[0].speed == 0)) {
			Unit_SetOrientation(unit, unit->orientation[0].current + r, true, 0);
		}
	}

	if (ui->flags.canWobble && unit->o.flags.s.isWobbling) {
		unit->wobbleIndex = Tools_Random_256() & 7;
	} else if (ui->o.flags.blurTile) {
		/* Use wobbleIndex for blur effect instead of a global
		 * variable because we only want the unit's wobble amount to
		 * change when it moves.
		 *
		 * Sandworms are in three segments, so increase its frames by
		 * 3 at a time.
		 */
		if (unit->o.type == UNIT_SANDWORM) {
			unit->wobbleIndex = (unit->wobbleIndex + 3) & 7;
		} else {
			unit->wobbleIndex = (unit->wobbleIndex + 1) & 7;
		}
	} else {
		unit->wobbleIndex = 0;
	}

	d = Tile_GetDistance(newPosition, unit->currentDestination);
	packed = Tile_PackTile(newPosition);

	if (ui->flags.isTracked && d < 48) {
		Unit *u;
		u = Unit_Get_ByPackedTile(packed);

		/* Driving over a foot unit */
		if (u != NULL && g_table_unitInfo[u->o.type].movementType == MOVEMENT_FOOT && u->o.flags.s.allocated) {
			Unit_Unselect(u);
			Unit_UntargetMe(u);
			u->o.script.variables[1] = 1;
			Unit_Server_SetAction(u, ACTION_DIE);
		} else {
			uint16 type = Map_GetLandscapeType(packed);
			/* Produce tracks in the sand */
			if ((type == LST_NORMAL_SAND || type == LST_ENTIRELY_DUNE) && g_map[packed].overlaySpriteID == 0) {
				uint8 animationID = Orientation_256To8(unit->orientation[0].current);

				assert(animationID < 8);
				Animation_Start(g_table_animation_unitMove[animationID], unit->o.position, 0, unit->o.houseID, 5);
			}
		}
	}

	Unit_UpdateMap(0, unit);

	if (ui->movementType == MOVEMENT_WINGER) {
		unit->o.flags.s.animationFlip = !unit->o.flags.s.animationFlip;
	}

	currentDestination = unit->currentDestination;
	distance = Tile_GetDistance(newPosition, currentDestination);

	if (unit->o.type == UNIT_SONIC_BLAST) {
		Unit *u;
		uint16 damage;

		damage = (unit->o.hitpoints / 4) + 1;
		ret = false;

		u = Unit_Get_ByPackedTile(packed);

		if (u != NULL) {
			if (!g_table_unitInfo[u->o.type].flags.sonicProtection) {
				Unit_Damage(u, damage, 0);
			}
		} else {
			Structure *s;

			s = Structure_Get_ByPackedTile(packed);

			if (s != NULL) {
				/* ENHANCEMENT -- make sonic blast trigger counter attack, but
				 * do not warn about base under attack (original behaviour). */
				if (g_dune2_enhanced
						&& !House_IsHuman(s->o.houseID)
						&& !House_AreAllied(s->o.houseID, unit->o.houseID)) {
					Structure_HouseUnderAttack(s->o.houseID);
				}

				Structure_Damage(s, damage, 0);
			} else {
				if (Map_GetLandscapeType(packed) == LST_WALL && g_table_structureInfo[STRUCTURE_WALL].o.hitpoints > damage) Tools_Random_256();
			}
		}

		if (unit->o.hitpoints < (ui->damage / 2)) {
			unit->o.flags.s.bulletIsBig = true;
		}

		if (--unit->o.hitpoints == 0 || unit->fireDelay == 0) {
			Unit_Remove(unit);
		}
	} else {
		if (unit->o.type == UNIT_BULLET) {
			uint16 type = Map_GetLandscapeType(Tile_PackTile(newPosition));
			if (type == LST_WALL || type == LST_STRUCTURE) {
				if (Tools_Index_GetType(unit->originEncoded) == IT_STRUCTURE) {
					if (g_map[Tile_PackTile(newPosition)].houseID == unit->o.houseID) {
						type = LST_NORMAL_SAND;
					}
				}
			}

			if (type == LST_WALL || type == LST_STRUCTURE || type == LST_ENTIRELY_MOUNTAIN) {
				unit->o.position = newPosition;

				Map_MakeExplosion((ui->explosionType + unit->o.hitpoints / 10) & 3, unit->o.position, unit->o.hitpoints, unit->originEncoded);

				Unit_Remove(unit);
				return true;
			}
		}

		ret = (unit->distanceToDestination < distance || distance < 16) ? true : false;

		if (ret) {
			if (ui->flags.isBullet) {
				if (unit->fireDelay == 0 || unit->o.type == UNIT_MISSILE_TURRET) {
					if (unit->o.type == UNIT_MISSILE_HOUSE) {
						uint8 i;

						for (i = 0; i < 17; i++) {
							static const int16 offsetX[17] = { 0, 0, 200, 256, 200, 0, -200, -256, -200, 0, 400, 512, 400, 0, -400, -512, -400 };
							static const int16 offsetY[17] = { 0, -256, -200, 0, 200, 256, 200, 0, -200, -512, -400, 0, 400, 512, 400, 0, -400 };
							tile32 p = newPosition;
							p.y += offsetY[i] * (g_replicaMode ? 2 : 1); /* Death Hand: twice the radius. */
							p.x += offsetX[i] * (g_replicaMode ? 2 : 1);

							if (Tile_IsValid(p)) {
								Map_MakeExplosion(ui->explosionType, p, g_replicaMode ? 50 : 200, 0); /* Death Hand: 50 damage per blast (was 200). */
							}
						}

						/* The blast leaves a toxic cloud behind. */
						if (g_replicaMode)
							Explosion_ToxicCloud_Add(newPosition, 64 + 16, unit->o.houseID);
					} else if (ui->explosionType != 0xFFFF) {
						if (ui->flags.impactOnSand && g_map[Tile_PackTile(unit->o.position)].index == 0 && Map_GetLandscapeType(Tile_PackTile(unit->o.position)) == LST_NORMAL_SAND) {
							Map_MakeExplosion(EXPLOSION_SAND_BURST, newPosition, unit->o.hitpoints, unit->originEncoded);
						} else if (unit->o.type == UNIT_MISSILE_DEVIATOR) {
							Map_DeviateArea(ui->explosionType, newPosition, 32, unit->o.houseID);
						} else {
							Map_MakeExplosion((ui->explosionType + unit->o.hitpoints / 20) & 3, newPosition, unit->o.hitpoints, unit->originEncoded);
						}
					}

					Unit_Remove(unit);
					return true;
				}
			} else if (ui->flags.isGroundUnit) {
				if (Unit_IsMoving(unit)) newPosition = currentDestination;
				unit->targetPreLast = unit->targetLast;
				unit->targetLast    = unit->o.position;
				unit->currentDestination.x = 0;
				unit->currentDestination.y = 0;

				if (unit->o.flags.s.degrades && (Tools_Random_256() & 3) == 0) {
					if (!g_replicaMode) {
						Unit_Damage(unit, 1, 0);
					} else if (unit->o.hitpoints > ui->o.hitpoints / 2) {
						/* Replica: wear from the sand is no attack, so nobody shouts about it, and
						 * it stops at half of the hitpoints.
						 */
						unit->o.hitpoints--;
					}
				}

				if (unit->o.type == UNIT_SABOTEUR) {
					bool detonate = (Map_GetLandscapeType(Tile_PackTile(newPosition)) == LST_WALL);

					if (!detonate) {
						if (enhancement_targetted_sabotage) {
							/* ENHANCEMENT -- Only detonate if the action was a sabotage or a targetted sabotage. */
							detonate = ((unit->actionID == ACTION_SABOTAGE) || (unit->actionID == ACTION_MOVE && unit->detonateAtTarget)) &&
								(Tile_GetDistance(newPosition, Tools_Index_GetTile(unit->targetMove)) < 16);
						} else if (enhancement_fix_firing_logic) {
							/* ENHANCEMENT -- Saboteurs tend to forget their goal, depending on terrain and game speed: to blow up on reaching their destination. */
							detonate = (unit->targetMove != 0 && Tile_GetDistance(newPosition, Tools_Index_GetTile(unit->targetMove)) < 16);
						} else {
							detonate = (unit->targetMove != 0 && Tile_GetDistance(unit->o.position, Tools_Index_GetTile(unit->targetMove)) < 32);
						}
					}

					if (detonate) {
						Map_MakeExplosion(EXPLOSION_SABOTEUR_DEATH, newPosition, 500, 0);

						/* ENHANCEMENT -- Use Unit_Remove so that the saboteur is cleared from the map. */
						Unit_Remove(unit);
						return true;
					}
				}

				Unit_SetSpeed(unit, 0);

				if (unit->targetMove == Tools_Index_Encode(packed, IT_TILE)) {
					unit->targetMove = 0;
				}

				{
					Structure *s;

					s = Structure_Get_ByPackedTile(packed);
					if (s != NULL) {
						unit->targetPreLast.x = 0;
						unit->targetPreLast.y = 0;
						unit->targetLast.x    = 0;
						unit->targetLast.y    = 0;

						if (g_replicaMode && s->o.type == STRUCTURE_REPAIR && unit->o.index < UNIT_INDEX_MAX
								&& House_IsHuman(Unit_GetHouseID(unit))) {
							unit->targetLast = s_repairFrom[unit->o.index];
							s_repairFrom[unit->o.index].x = 0;
							s_repairFrom[unit->o.index].y = 0;
						}

						Unit_EnterStructure(unit, s);
						return true;
					}
				}

				if (unit->o.type != UNIT_SANDWORM) {
					if (g_map[packed].groundSpriteID == g_bloomSpriteID) {
						isSpiceBloom = true;
					} else if (g_map[packed].groundSpriteID == g_bloomSpriteID + 1) {
						isSpecialBloom = true;
					}
				}

				/* For brutal AI following a plan, check if our ambush has been detected. */
				if (unit->aiSquad != SQUADID_INVALID) {
					uint16 enemy = UnitAI_GetAnyEnemyInRange(unit);

					if (enemy != 0)
						UnitAI_AbortMission(unit, enemy);
				}
			}
		}
	}

	unit->distanceToDestination = distance;
	unit->o.position = newPosition;

	Unit_UpdateMap(1, unit);

	if (isSpecialBloom)
		Map_Bloom_ExplodeSpecial(packed, Unit_GetHouseID(unit));

	if (isSpiceBloom)
		Map_Bloom_ExplodeSpice(packed, 1 << Unit_GetHouseID(unit));

	return ret;
}

/* A unit in the middle of a fight: hit or firing a moment ago.  What it says when
 * selected depends on it ("Under attack!" rather than "Reporting.").
 */
#define ENGAGED_HIT_TICKS   (6 * 60)
#define ENGAGED_FIRE_TICKS  (4 * 60)

static int64_t s_lastHit[UNIT_INDEX_MAX];
static int64_t s_lastFired[UNIT_INDEX_MAX];

void
Unit_NoteHit(const Unit *u)
{
	if (u->o.index < UNIT_INDEX_MAX)
		s_lastHit[u->o.index] = g_timerGame;
}

void
Unit_NoteFired(const Unit *u)
{
	if (u->o.index < UNIT_INDEX_MAX)
		s_lastFired[u->o.index] = g_timerGame;
}

bool
Unit_HasFiredWithin(const Unit *u, int ticks)
{
	if (u->o.index >= UNIT_INDEX_MAX)
		return false;

	const int64_t fired = s_lastFired[u->o.index];

	return fired > g_tickScenarioStart && g_timerGame - fired < ticks;
}

#define KICK_TICKS 20

/* The gun of a tank jolts back as it fires, and eases forward again.  Only for show. */
float
Unit_TurretKick(const Unit *u)
{
	const UnitInfo *ui = &g_table_unitInfo[u->o.type];

	if (!g_replicaMode || u->o.index >= UNIT_INDEX_MAX || ui->turretSpriteID == 0xFFFF || ui->bulletType != UNIT_BULLET)
		return 0.0f;

	const int64_t fired = s_lastFired[u->o.index];
	const int64_t age = g_timerGame - fired;

	if (fired <= g_tickScenarioStart || age < 0 || age >= KICK_TICKS)
		return 0.0f;

	const float left = 1.0f - (float)age / KICK_TICKS;

	return left * left;
}

bool
Unit_IsEngaged(const Unit *u)
{
	if (u->o.index >= UNIT_INDEX_MAX)
		return false;

	const int64_t hit = s_lastHit[u->o.index], fired = s_lastFired[u->o.index];

	/* A time from before this game (or another unit that had the index) does not count. */
	return (hit > g_tickScenarioStart && g_timerGame - hit < ENGAGED_HIT_TICKS)
		|| (fired > g_tickScenarioStart && g_timerGame - fired < ENGAGED_FIRE_TICKS);
}

/* In a fight against at least three enemies close by, and twice as many as there are friends. */
static bool
Unit_IsOverwhelmed(const Unit *u)
{
	PoolFindStruct find;
	int enemies = 0, friends = 0;

	for (const Unit *v = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID); v != NULL; v = Unit_FindNext(&find)) {
		if (v->o.flags.s.isNotOnMap || v->o.type == UNIT_SANDWORM || g_table_unitInfo[v->o.type].damage == 0)
			continue;

		if (Tile_GetDistance(u->o.position, v->o.position) > 7 * 256)
			continue;

		if (House_AreAllied(Unit_GetHouseID(u), Unit_GetHouseID(v))) {
			friends++;
		} else {
			enemies++;
		}
	}

	return enemies >= 3 && enemies >= 2 * friends;
}

/* Being selected in a fight: false if it isn't in one, or has nothing to say about it. */
static bool
Unit_SayInFight(const Unit *u)
{
	if (!Unit_IsEngaged(u))
		return false;

	return (Unit_IsOverwhelmed(u) && Audio_PlayRadioVoice(u->o.index, RADIO_OVERWHELMED))
		|| Audio_PlayRadioVoice(u->o.index, RADIO_BUSY);
}

/* Taking an order, shouting in a fight.  False to use the original sample. */
bool
Unit_SayOrder(const Unit *u)
{
	return (Unit_IsEngaged(u) && Audio_PlayRadioVoice(u->o.index, RADIO_BUSY_ORDER))
		|| Audio_PlayRadioVoice(u->o.index, RADIO_ACKNOWLEDGE);
}

/**
 * Applies damages to the given unit.
 *
 * @param unit The Unit to apply damages on.
 * @param damage The amount of damage to apply.
 * @param range ??.
 * @return True if and only if the unit has no hitpoints left.
 */
bool Unit_Damage(Unit *unit, uint16 damage, uint16 range)
{
	const UnitInfo *ui;
	bool alive = false;
	uint8 houseID;

	if (unit == NULL || !unit->o.flags.s.allocated) return false;

	ui = &g_table_unitInfo[unit->o.type];

	if (!ui->flags.isNormalUnit && unit->o.type != UNIT_SANDWORM) return false;

	if (unit->o.hitpoints != 0) alive = true;
	if (damage != 0) Unit_NoteHit(unit);

	if (unit->o.hitpoints >= damage) {
		unit->o.hitpoints -= damage;
	} else {
		unit->o.hitpoints = 0;
	}

	Unit_Deviation_Decrease(unit, 0);

	houseID = Unit_GetHouseID(unit);

	if (unit->o.hitpoints == 0) {
		const uint16 packed = Tile_PackTile(unit->o.position);

		/* AI houses replace their fallen guards. */
		UnitAI_RegisterGuardLoss(unit);

		Unit_RemovePlayer(unit);

		if (unit->o.type == UNIT_HARVESTER)
			Map_FillCircleWithSpice(packed, unit->amount / 32);

		if (unit->o.type == UNIT_SABOTEUR) {
			Server_Send_PlayVoiceAtTile(FLAG_HOUSE_ALL,
					VOICE_SABOTEUR_DESTROYED, packed);
		} else if (!ui->o.flags.noMessageOnDeath && alive) {
			if (g_campaignID > 3) {
				Server_Send_PlayVoiceAtTile(FLAG_HOUSE_ALL,
						VOICE_HARKONNEN_UNIT_DESTROYED + houseID, packed);
			} else {
				Server_Send_PlayVoiceAtTile(1 << houseID,
						VOICE_HARKONNEN_UNIT_DESTROYED + houseID, packed);
				Server_Send_PlayVoiceAtTile(FLAG_HOUSE_ALL & ~(1 << houseID),
						VOICE_ENEMY_UNIT_DESTROYED, packed);
			}
		}

		Unit_Server_SetAction(unit, ACTION_DIE);
		return true;
	}

	if (range != 0) {
		Map_MakeExplosion((damage < 25) ? EXPLOSION_HIT_SMALL : EXPLOSION_HIT_MEDIUM, unit->o.position, 0, 0);
	}

	if (!House_IsHuman(houseID)
			&& unit->actionID == ACTION_AMBUSH
			&& unit->o.type != UNIT_HARVESTER) {
		Unit_Server_SetAction(unit, ACTION_ATTACK);
	}

	/* For brutal AI, give up sneak attack if we are attacked. */
	UnitAI_AbortMission(unit, 0);

	if (unit->o.hitpoints >= ui->o.hitpoints / 2) return false;

	if (unit->o.type == UNIT_SANDWORM) {
		Unit_Server_SetAction(unit, ACTION_DIE);
	}

	if (unit->o.type == UNIT_TROOPERS || unit->o.type == UNIT_INFANTRY) {
		unit->o.type += 2;
		ui = &g_table_unitInfo[unit->o.type];
		unit->o.hitpoints = ui->o.hitpoints;

		Unit_UpdateMap(2, unit);

		if (Tools_Random_256() < g_table_houseInfo[unit->o.houseID].toughness) {
			Unit_Server_SetAction(unit, ACTION_RETREAT);
		}

		if (enhancement_infantry_squad_death_animations) {
			uint16 animationUnitID = g_table_landscapeInfo[Map_GetLandscapeType(Tile_PackTile(unit->o.position))].isSand ? 0 : 1;
			Animation_Start(g_table_animation_unitScript2[animationUnitID], unit->o.position, 0, Unit_GetHouseID(unit), 4);
			Remains_AddAnimation(g_table_animation_unitScript2[animationUnitID], 4, Unit_GetHouseID(unit), unit->o.position);
		}
	}

	if (ui->movementType != MOVEMENT_TRACKED && ui->movementType != MOVEMENT_HARVESTER && ui->movementType != MOVEMENT_WHEELED) return false;

	/* Replica: a unit that smokes already goes on smoking, for as long as after its first hit,
	 * rather than starting over.  Its smoke rises for 4 steps, stays, and thins out from step 21
	 * to 33 (Viewport_DrawUnit), so go back to where it is as thick as it is now.
	 */
	if (unit->o.flags.s.isSmoking && unit->spriteOffset > 0) {
		const int age = unit->spriteOffset & 0x3F;

		if (age > 21) {
			unit->spriteOffset = clamp(1, (33 - age + 1) / 3, 4);
		} else if (age >= 8) {
			unit->spriteOffset = 4 + (age & 3);
		}
		return false;
	}

	unit->o.flags.s.isSmoking = true;
	unit->spriteOffset = 0;
	unit->timer = 0;

	return false;
}

/**
 * Untarget the given Unit.
 *
 * @param unit The Unit to untarget.
 */
void
Unit_UntargetEncodedIndex(uint16 encoded)
{
	PoolFindStruct find;

	for (Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID);
			u != NULL;
			u = Unit_FindNext(&find)) {
		if (u->targetMove == encoded) u->targetMove = 0;
		if (u->targetAttack == encoded) u->targetAttack = 0;
		if (u->o.script.variables[4] == encoded) Object_Script_Variable4_Clear(&u->o);
	}
}

void Unit_UntargetMe(Unit *unit)
{
	PoolFindStruct find;
	uint16 encoded = Tools_Index_Encode(unit->o.index, IT_UNIT);

	Object_Script_Variable4_Clear(&unit->o);

	Unit_UntargetEncodedIndex(encoded);

	for (Structure *s = Structure_FindFirst(&find, HOUSE_INVALID, STRUCTURE_INVALID);
			s != NULL;
			s = Structure_FindNext(&find)) {
		if (s->o.type != STRUCTURE_TURRET && s->o.type != STRUCTURE_ROCKET_TURRET) continue;
		if (s->o.script.variables[2] == encoded) s->o.script.variables[2] = 0;
	}

	UnitAI_DetachFromSquad(unit);
	Unit_RemoveFromTeam(unit);

	for (Team *t = Team_FindFirst(&find, HOUSE_INVALID);
			t != NULL;
			t = Team_FindNext(&find)) {
		if (t->target == encoded) t->target = 0;
	}
}

/**
 * Set the new orientation of the unit.
 *
 * @param unit The Unit to operate on.
 * @param orientation The new orientation of the unit.
 * @param rotateInstantly If true, rotation is instant. Else the unit turns over the next few ticks slowly.
 * @param level 0 = base, 1 = top (turret etc).
 */
void Unit_SetOrientation(Unit *unit, int8 orientation, bool rotateInstantly, uint16 level)
{
	int16 diff;

	assert(level == 0 || level == 1);

	if (unit == NULL) return;

	unit->orientation[level].speed = 0;
	unit->orientation[level].target = orientation;

	if (rotateInstantly) {
		unit->orientation[level].current = orientation;
		return;
	}

	if (unit->orientation[level].current == orientation) return;

	/* ENHANCEMENT -- Carryalls sometimes circle around a tile when
	 * delivering reinforcements due to the turning radius.  Make them
	 * go straight ahead a little further before turning around.
	 */
	if (g_dune2_enhanced && (unit->o.type == UNIT_CARRYALL) && (level == 0)) {
		/* 10281 = integral of _stepX[0] .. _stepX[127]
		 *
		 * is the translation for turning pi radians, or twice turning radius,
		 * when moving a distance of 128 per angle.  Add a small fudge factor.
		 */
		const int turning_radius = 32 + 10281 * unit->speed / (2 * 128 * (g_table_unitInfo[unit->o.type].turningSpeed * 4));
		tile32 circle;

		circle = Tile_MoveByDirectionUnbounded(unit->o.position, unit->orientation[0].current + 64, turning_radius);
		if (Tile_GetDistance(circle, unit->currentDestination) < turning_radius)
			return;

		circle = Tile_MoveByDirectionUnbounded(unit->o.position, unit->orientation[0].current - 64, turning_radius);
		if (Tile_GetDistance(circle, unit->currentDestination) < turning_radius)
			return;
	}

	unit->orientation[level].speed = g_table_unitInfo[unit->o.type].turningSpeed * 4;

	diff = orientation - unit->orientation[level].current;

	if ((diff > -128 && diff < 0) || diff > 128) {
		unit->orientation[level].speed = -unit->orientation[level].speed;
	}
}

/**
 * Selects the given unit.
 *
 * @param unit The Unit to select.
 */
void Unit_Select(Unit *unit)
{
	int iter;
	assert(unit != NULL);

	if (Unit_IsSelected(unit))
		return;

	if (unit != NULL && !unit->o.flags.s.allocated && !g_debugGame) {
		unit = NULL;
	}

	if (unit != NULL && (unit->o.seenByHouses & (1 << g_playerHouseID)) == 0 && !g_debugGame) {
		unit = NULL;
	}

	if (Unit_AnySelected()) {
		for (Unit *u = Unit_FirstSelected(&iter); u != NULL; u = Unit_NextSelected(&iter)) {
			Unit_UpdateMap(2, u);
		}
	}

	if (unit == NULL) {
		Unit_UnselectAll();

		GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
		return;
	}

	if (Unit_GetHouseID(unit) == g_playerHouseID) {
		const UnitInfo *ui;

		ui = &g_table_unitInfo[unit->o.type];

		/* Plays the 'reporting' sound file, or in a fight "Under attack!" and the like. */
		const bool busy = Unit_SayInFight(unit);

		if (unit->o.type != UNIT_SANDWORM && !busy
				&& !Audio_PlayRadioVoice(unit->o.index, RADIO_SELECT)) {
			const enum SampleID sampleID
				= (ui->movementType == MOVEMENT_FOOT)
				? SAMPLE_YES_SIR : SAMPLE_REPORTING;

			Audio_PlaySample(sampleID, 255, 0.0);
		}

		GUI_DisplayHint(g_playerHouseID, ui->o.hintStringID, ui->o.spriteID);
	}

	for (int i = 0; i < MAX_SELECTABLE_UNITS; i++) {
		if (g_unitSelected[i] == NULL) {
			g_unitSelected[i] = unit;
			GUI_ChangeSelectionType(SELECTIONTYPE_UNIT);
			break;
		}
	}

	for (Unit *u = Unit_FirstSelected(&iter); u != NULL; u = Unit_NextSelected(&iter)) {
		Unit_UpdateMap(2, u);
	}

	Map_SetSelectionObjectPosition(0xFFFF);
}

/**
 * Create a unit (and a carryall if needed).
 *
 * @param houseID The House of the new Unit.
 * @param typeID The type of the new Unit.
 * @param destination To where on the map this Unit should move.
 * @return The new created Unit, or NULL if something failed.
 */
Unit *
Unit_CreateWrapper(uint8 houseID, enum UnitType typeID, uint16 destination)
{
	House *h;
	int8 orientation;
	Unit *unit;
	Unit *carryall;

	const uint16 packed = Map_Server_FindLocationTile(Tools_Random_256() & 3, houseID);
	tile32 tile = Tile_UnpackTile(packed);

	h = House_Get_ByIndex(houseID);

	{
		tile32 t;
		t.x = 0x2000;
		t.y = 0x2000;
		orientation = Tile_GetDirection(tile, t);
	}

	if (g_table_unitInfo[typeID].movementType == MOVEMENT_WINGER) {
		g_validateStrictIfZero++;
		unit = Unit_Create(UNIT_INDEX_INVALID, typeID, houseID, tile, orientation);
		g_validateStrictIfZero--;

		if (unit == NULL) return NULL;

		unit->o.flags.s.byScenario = true;

		if (destination != 0) {
			Unit_SetDestination(unit, destination);
		}

		return unit;
	}

	g_validateStrictIfZero++;
	carryall = Unit_Create(UNIT_INDEX_INVALID, UNIT_CARRYALL, houseID, tile, orientation);
	g_validateStrictIfZero--;

	if (carryall == NULL) {
		if (typeID == UNIT_HARVESTER && h->harvestersIncoming == 0) h->harvestersIncoming++;
		return NULL;
	}

	carryall->o.flags.s.byScenario = true;

	tile.x = 0xFFFF;
	tile.y = 0xFFFF;

	g_validateStrictIfZero++;
	unit = Unit_Create(UNIT_INDEX_INVALID, typeID, houseID, tile, 0);
	g_validateStrictIfZero--;

	if (unit == NULL) {
		Unit_Remove(carryall);
		if (typeID == UNIT_HARVESTER && h->harvestersIncoming == 0) h->harvestersIncoming++;
		return NULL;
	}

	carryall->o.flags.s.inTransport = true;
	carryall->o.linkedID = unit->o.index & 0xFF;
	if (typeID == UNIT_HARVESTER) unit->amount = 1;

	if (destination != 0) {
		Unit_SetDestination(carryall, destination);
	}

	return unit;
}

/**
 * Find a target around the given packed tile.
 *
 * @param packed The packed tile around where to look.
 * @return A packed tile where a Unit/Structure is, or the given packed tile if nothing found.
 */
uint16 Unit_FindTargetAround(uint16 packed)
{
	static const int16 around[] = {0, -1, 1, -64, 64, -65, -63, 65, 63};

	uint8 i;

	if (enhancement_i_mean_where_i_clicked)
		return packed;

	if (g_selectionType == SELECTIONTYPE_PLACE) return packed;

	if (Structure_Get_ByPackedTile(packed) != NULL) return packed;

	if (Map_GetLandscapeType(packed) == LST_BLOOM_FIELD) return packed;

	for (i = 0; i < lengthof(around); i++) {
		Unit *u;

		u = Unit_Get_ByPackedTile(packed + around[i]);
		if (u == NULL || Unit_IsOffLimits(g_playerHouseID, u)) continue;

		return Tile_PackTile(u->o.position);
	}

	return packed;
}

/**
 * Check if the position the unit is on is already occupied.
 *
 * @param unit The Unit to operate on.
 * @return True if and only if the position of the unit is already occupied.
 */
bool Unit_IsTileOccupied(Unit *unit)
{
	const UnitInfo *ui;
	uint16 packed;
	Unit *unit2;
	uint16 speed;

	if (unit == NULL) return true;

	ui = &g_table_unitInfo[unit->o.type];
	packed = Tile_PackTile(unit->o.position);

	speed = g_table_landscapeInfo[Map_GetLandscapeType(packed)].movementSpeed[ui->movementType];
	if (speed == 0) return true;

	if (unit->o.type == UNIT_SANDWORM || ui->movementType == MOVEMENT_WINGER) return false;

	unit2 = Unit_Get_ByPackedTile(packed);
	if (unit2 != NULL && unit2 != unit) {
		if (House_AreAllied(Unit_GetHouseID(unit2), Unit_GetHouseID(unit))) return true;
		if (ui->movementType != MOVEMENT_TRACKED) return true;
		if (g_table_unitInfo[unit2->o.type].movementType != MOVEMENT_FOOT) return true;
	}

	return (Structure_Get_ByPackedTile(packed) != NULL);
}

/**
 * Set the speed of a Unit.
 *
 * @param unit The Unit to operate on.
 * @param speed The new speed of the unit (a percent value between 0 and 255).
 */
void Unit_SetSpeed(Unit *unit, uint16 speed)
{
	uint16 speedPerTick;

	assert(unit != NULL);

	speedPerTick = 0;

	unit->speed          = 0;
	unit->speedRemainder = 0;
	unit->speedPerTick   = 0;

	if (speed == 0) return;

	/* Patrolling ornithopters circle slowly. */
	{
		uint16_t limited = speed;

		if (Airwing_LimitSpeed(unit, &limited)) speed = limited;
	}

	if (unit->o.type == UNIT_HARVESTER) {
		speed = ((255 - unit->amount) * speed) / 256;
	}

	if (speed == 0 || speed >= 256) {
		unit->movingSpeed = 0;
		return;
	}

	unit->movingSpeed = speed & 0xFF;
	{
		uint16 factor = g_table_unitInfo[unit->o.type].movingSpeedFactor;

		/* Worms hunting harvesters (the high threat) are very fast. */
		if (unit->o.type == UNIT_SANDWORM && Unit_SandwormsHuntHarvesters(NULL))
			factor = 15;

		/* Replica: the frigates take their time. */
		if (g_replicaMode && unit->o.type == UNIT_FRIGATE)
			factor = factor * 3 / 4;

		speed = factor * speed / 256;
	}
	speed = Tools_AdjustToGameSpeed(speed, 1, 255, false);

	speedPerTick = speed << 4;

	if ((speed >> 4) != 0) {
		speedPerTick = 255;

		if (!enhancement_true_unit_movement_speed) {
			speed >>= 4;
			speed <<= 4;
		}
	} else {
		speed = 16;
	}

	/* Replica: loaded carryalls, and aircraft in a sandstorm, are slower. */
	speed = max(1, (uint16)(speed * Airwing_SpeedScale(unit) + 0.5f));

	unit->speed = speed & 0xFF;
	unit->speedPerTick = speedPerTick & 0xFF;
}

/**
 * Create a new bullet Unit.
 *
 * @param position Where on the map this bullet Unit is created.
 * @param typeID The type of the new bullet Unit.
 * @param houseID The House of the new bullet Unit.
 * @param damage The hitpoints of the new bullet Unit.
 * @param target The target of the new bullet Unit.
 * @return The new created Unit, or NULL if something failed.
 */
Unit *
Unit_CreateBullet(tile32 position, enum UnitType type, uint8 houseID, uint16 damage, uint16 target)
{
	const UnitInfo *ui;
	tile32 tile;

	if (!Tools_Index_IsValid(target)) return NULL;

	ui = &g_table_unitInfo[type];
	tile = Tools_Index_GetTile(target);

	const enum HouseFlag houses
		= (g_campaign_selected == CAMPAIGNID_MULTIPLAYER)
		? Map_FindHousesInRadius(position, 9)
		: FLAG_HOUSE_ALL;

	/* Replica: a shot shows everyone where it came from, but not one an AI unit
	 * fires at a sandworm: the worm would have its guard "discovered", and eat it
	 * (see Unit_Sandworm_IsHiddenGuard).
	 */
	const Unit *targetUnit = Tools_Index_GetUnit(target);
	const bool reveal = !(g_replicaMode && !House_IsHuman(houseID)
			&& targetUnit != NULL && targetUnit->o.type == UNIT_SANDWORM);

	switch (type) {
		case UNIT_MISSILE_HOUSE:
		case UNIT_MISSILE_ROCKET:
		case UNIT_MISSILE_TURRET:
		case UNIT_MISSILE_DEVIATOR:
		case UNIT_MISSILE_TROOPER: {
			int8 orientation;
			Unit *bullet;
			Unit *u;

			orientation = Tile_GetDirection(position, tile);

			bullet = Unit_Create(UNIT_INDEX_INVALID, type, houseID, position, orientation);
			if (bullet == NULL) return NULL;

			Server_Send_PlaySoundAtTile(houses,
					ui->bulletSound, position);

			bullet->targetAttack = target;
			bullet->o.hitpoints = damage;
			bullet->currentDestination = tile;

			if (type != UNIT_MISSILE_HOUSE)
				DayNight_NoteMuzzleFlash(position, type != UNIT_MISSILE_TROOPER);

			if (ui->flags.notAccurate) {
				bullet->currentDestination = Tile_MoveByRandom(tile, (Tools_Random_256() & 0xF) != 0 ? Tile_GetDistance(position, tile) / 256 + 8 : Tools_Random_256() + 8, false);
			}

			bullet->fireDelay = ui->fireDistance & 0xFF;

			u = Tools_Index_GetUnit(target);
			if (u != NULL && g_table_unitInfo[u->o.type].movementType == MOVEMENT_WINGER) {
				bullet->fireDelay <<= 1;

				/* Replica: fired at an aircraft, it is aimed ahead of it. */
				Airwing_AimBullet(bullet, true);
			}

			if (type != UNIT_MISSILE_HOUSE && reveal) {
				Tile_RemoveFogInRadius(houses, UNVEILCAUSE_BULLET_FIRED,
						bullet->o.position, 2);
			}

			return bullet;
		}

		case UNIT_BULLET:
		case UNIT_SONIC_BLAST: {
			int8 orientation;
			tile32 t;
			Unit *bullet;

			orientation = Tile_GetDirection(position, tile);

			t = Tile_MoveByDirection(Tile_MoveByDirection(position, 0, 32), orientation, 128);

			bullet = Unit_Create(UNIT_INDEX_INVALID, type, houseID, t, orientation);
			if (bullet == NULL) return NULL;

			if (type == UNIT_SONIC_BLAST) {
				bullet->fireDelay = ui->fireDistance & 0xFF;
			}

			bullet->currentDestination = tile;
			bullet->o.hitpoints = damage;

			if (damage > 15) bullet->o.flags.s.bulletIsBig = true;

			if (type == UNIT_BULLET)
				DayNight_NoteMuzzleFlash(t, damage > 15);

			if (reveal) {
				Tile_RemoveFogInRadius(houses, UNVEILCAUSE_BULLET_FIRED,
						bullet->o.position, 2);
			}

			return bullet;
		}

		default: return NULL;
	}
}

/**
 * Display status text for the given unit.
 *
 * @param unit The Unit to display status text for.
 */
void Unit_DisplayStatusText(const Unit *unit)
{
	const UnitInfo *ui;
	char buffer[81];

	if (unit == NULL) return;

	ui = &g_table_unitInfo[unit->o.type];

	if (unit->o.type == UNIT_SANDWORM) {
		snprintf(buffer, sizeof(buffer), "%s", String_Get_ByIndex(ui->o.stringID_abbrev));
	} else {
		const char *houseName = g_table_houseInfo[Unit_GetHouseID(unit)].name;
		if (g_table_languageInfo[g_gameConfig.language].noun_before_adj) {
			snprintf(buffer, sizeof(buffer), "%s %s", String_Get_ByIndex(ui->o.stringID_abbrev), houseName);
		} else {
			snprintf(buffer, sizeof(buffer), "%s %s", houseName, String_Get_ByIndex(ui->o.stringID_abbrev));
		}
	}

	if (unit->o.type == UNIT_HARVESTER) {
		uint16 stringID;

		stringID = STR_IS_D_PERCENT_FULL;

		if (unit->actionID == ACTION_HARVEST && unit->amount < 100) {
			uint16 type = Map_GetLandscapeType(Tile_PackTile(unit->o.position));

			if (type == LST_SPICE || type == LST_THICK_SPICE) stringID = STR_IS_D_PERCENT_FULL_AND_HARVESTING;
		}

		if (unit->actionID == ACTION_MOVE && Tools_Index_GetStructure(unit->targetMove) != NULL) {
			stringID = STR_IS_D_PERCENT_FULL_AND_HEADING_BACK;
		} else {
			if (unit->o.script.variables[4] != 0) {
				stringID = STR_IS_D_PERCENT_FULL_AND_AWAITING_PICKUP;
			}
		}

		if (unit->amount == 0) stringID += 4;

		{
			size_t len = strlen(buffer);
			char *s = buffer + len;

			snprintf(s, sizeof(buffer) - len, String_Get_ByIndex(stringID), unit->amount);
		}
	}

	{
		/* add a dot "." at the end of the buffer */
		size_t len = strlen(buffer);
		if (len < sizeof(buffer) - 1) {
			buffer[len] = '.';
			buffer[len + 1] = '\0';
		}
	}
	MsgLog_Mute(true);   /* The status of the selection is not news. */
	GUI_DisplayText(buffer, 2);
	MsgLog_Mute(false);
}

void Unit_DisplayGroupStatusText(void)
{
	if (!Unit_AnySelected())
		return;

	int highest_priority = -1;
	Unit *best_candidate = NULL;
	int iter;
	
	for (Unit *u = Unit_FirstSelected(&iter); u != NULL; u = Unit_NextSelected(&iter)) {
		const UnitInfo *ui = &g_table_unitInfo[u->o.type];
		int priority = ui->o.priorityTarget;

		/* Harvester status text contains important information! */
		if (u->o.type == UNIT_HARVESTER)
			priority = 1000 + u->amount;

		if (highest_priority < priority) {
			highest_priority = priority;
			best_candidate = u;
		}
	}

	if (best_candidate != NULL)
		Unit_DisplayStatusText(best_candidate);
}

/**
 * Hide a unit from the viewport. Happens when a unit enters a structure or
 *  gets picked up by a carry-all.
 *
 * @param unit The Unit to hide.
 */
void Unit_Hide(Unit *unit)
{
	if (unit == NULL) return;

	unit->o.flags.s.bulletIsBig = true;
	Unit_UpdateMap(0, unit);
	unit->o.flags.s.bulletIsBig = false;

	Script_Reset(&unit->o.script, g_scriptUnit);
	Unit_UntargetMe(unit);
	Unit_Unselect(unit);

	unit->o.flags.s.isNotOnMap = true;
	Unit_HouseUnitCount_Remove(unit);
}

/**
 * Call a specified type of unit owned by the house to you.
 *
 * @param type The type of the Unit to find.
 * @param houseID The houseID of the Unit to find.
 * @param target To where the found Unit should move.
 * @param createCarryall Create a carryall if none found.
 * @return The found Unit, or NULL if none found.
 */
Unit *
Unit_CallUnitByType(enum UnitType type, uint8 houseID, uint16 target, bool createCarryall)
{
	PoolFindStruct find;
	Unit *unit = NULL;

	for (Unit *u = Unit_FindFirst(&find, houseID, type);
			u != NULL;
			u = Unit_FindNext(&find)) {
		if (u->o.linkedID != 0xFF) continue;
		if (u->targetMove != 0) continue;
		unit = u;
	}

	if (createCarryall && unit == NULL && type == UNIT_CARRYALL) {
		tile32 position;

		g_validateStrictIfZero++;
		position.x = 0;
		position.y = 0;
		unit = Unit_Create(UNIT_INDEX_INVALID, type, houseID, position, 96);
		g_validateStrictIfZero--;

		if (unit != NULL) unit->o.flags.s.byScenario = true;
	}

	if (unit != NULL) {
		unit->targetMove = target;

		Object_Script_Variable4_Set(&unit->o, target);
	}

	return unit;
}

/**
 * Handles what happens when the given unit enters into the given structure.
 *
 * @param unit The Unit.
 * @param s The Structure.
 */
void Unit_EnterStructure(Unit *unit, Structure *s)
{
	const StructureInfo *si;
	const UnitInfo *ui;

	if (unit == NULL || s == NULL) return;

	ui = &g_table_unitInfo[unit->o.type];
	si = &g_table_structureInfo[s->o.type];

	if (!unit->o.flags.s.allocated || s->o.hitpoints == 0) {
		Unit_Remove(unit);
		return;
	}

	/* Replica: a dying unit finishes dying outside; hiding it would stop its
	 * death script and leave a wreck for ever.
	 */
	if (unit->actionID == ACTION_DIE) return;

	unit->o.seenByHouses |= s->o.seenByHouses;
	Unit_Hide(unit);

	if (House_AreAllied(s->o.houseID, Unit_GetHouseID(unit))) {
		const enum StructureState state
			= si->o.flags.busyStateIsIncoming
			? STRUCTURE_STATE_READY : STRUCTURE_STATE_BUSY;
		Structure_Server_SetState(s, state);

		if (s->o.type == STRUCTURE_REPAIR) {
			uint16 countDown;

			Structure_StartRepair(s);

			countDown = ((ui->o.hitpoints - unit->o.hitpoints) * 256 / ui->o.hitpoints) * (ui->o.buildTime << 6) / 256;

			if (countDown > 1) {
				s->countDown = countDown;
			} else {
				s->countDown = 1;
			}
			/* ENHANCEMENT -- Units can be ejected prematurely, so don't restore hitpoints just yet. */
			/* unit->o.hitpoints = ui->o.hitpoints; */
			unit->o.flags.s.isSmoking = false;
			unit->spriteOffset = 0;
		}
		unit->o.linkedID = s->o.linkedID;
		s->o.linkedID = unit->o.index & 0xFF;
		return;
	}

	if (unit->o.type == UNIT_SABOTEUR) {
		Structure_Damage(s, 500, 1);
		Unit_Remove(unit);
		return;
	}

	/* Take over the building when low on hitpoints */
	if (s->o.hitpoints < si->o.hitpoints / 4) {
		enum HouseType capturer = Unit_GetHouseID(unit);
		House *h;

		/* ENHANCEMENT -- play structure captured voice. */
		if (enhancement_play_additional_voices) {
			Server_Send_PlayVoice(1 << capturer,
					VOICE_ENEMY_STRUCTURE_CAPTURED);
			Server_Send_PlayVoice(FLAG_HOUSE_ALL & ~(1 << capturer),
					VOICE_HARKONNEN_STRUCTURE_CAPTURED + s->o.houseID);
		}

		h = House_Get_ByIndex(s->o.houseID);
		s->o.houseID = capturer;
		h->structuresBuilt = Structure_GetStructuresBuilt(h);

		/* ENHANCEMENT -- recalculate the power and credits for the house losing the structure. */
		if (g_dune2_enhanced) House_CalculatePowerAndCredit(h);

		h = House_Get_ByIndex(s->o.houseID);
		h->structuresBuilt = Structure_GetStructuresBuilt(h);
		g_factoryWindowTotal = -1;

		if (s->o.linkedID != 0xFF) {
			Unit *u = Unit_Get_ByIndex(s->o.linkedID);
			if (u != NULL) u->o.houseID = Unit_GetHouseID(unit);
		}

		House_CalculatePowerAndCredit(h);
		Structure_UpdateMap(s);

		for (int i = 0; i < g_table_structure_layoutTileCount[si->layout]; i++)
			Structure_LayAIConcrete(Tile_PackTile(s->o.position) + g_table_structure_layoutTiles[si->layout][i]);

		/* ENHANCEMENT -- When taking over a structure, untarget it. Else you will destroy the structure you just have taken over very easily */
		if (enhancement_fix_firing_logic) Structure_UntargetMe(s);

		/* ENHANCEMENT -- When taking over a structure, unveil the fog around the structure. */
		if (g_dune2_enhanced)
			Structure_RemoveFog(UNVEILCAUSE_STRUCTURE_PLACED, s);
	} else {
		uint16 damage;

		/* ENHANCEMENT -- A bug in OpenDune made soldiers into quite effective engineers. */
		if (enhancement_soldier_engineers) {
			damage = s->o.hitpoints / 2;
		} else {
			damage = min(unit->o.hitpoints * 2, s->o.hitpoints / 2);
		}

		Structure_Damage(s, damage, 1);
	}

	Object_Script_Variable4_Clear(&s->o);

	Unit_Remove(unit);
}

static bool
Unit_StructureInRange(const Unit *unit, const Structure *s, uint16 distance)
{
	const enum StructureLayout layout = g_table_structureInfo[s->o.type].layout;
	tile32 curPosition;

	/* ENHANCEMENT -- units on guard normally only check the distance to
	 *
	 * curPosition.tile = s->o.position.tile + g_table_structure_layoutTileDiff[layout].tile;
	 *
	 * against their weapon range.  This means that they may not fire
	 * at a structure from a given position when on guard command,
	 * whereas they would fire at it when on attack command.
	 */
	if (!enhancement_fix_firing_logic) {
		curPosition.x = s->o.position.x + g_table_structure_layoutTileDiff[layout].x;
		curPosition.y = s->o.position.y + g_table_structure_layoutTileDiff[layout].y;
		return (Tile_GetDistance(unit->o.position, curPosition) <= distance);
	}

	for (int i = 0; i < g_table_structure_layoutSize[layout].height; i++) {
		for (int j = 0; j < g_table_structure_layoutSize[layout].width; j++) {
			curPosition.x = ((s->o.position.x & 0xFF00) + (j << 8)) | 0x80;
			curPosition.y = ((s->o.position.y & 0xFF00) + (i << 8)) | 0x80;

			if (Tile_GetDistance(unit->o.position, curPosition) <= distance)
				return true;
		}
	}

	return false;
}

/**
 * Gets the best target structure for the given unit.
 *
 * @param unit The Unit to get the best target for.
 * @param mode How to determine the best target.
 * @return The best target or NULL if none found.
 */
static const Structure *
Unit_FindBestTargetStructure(Unit *unit, uint16 mode)
{
	const Structure *best = NULL;
	uint16 bestPriority = 0;
	tile32 position;
	uint16 distance;
	PoolFindStruct find;

	if (unit == NULL) return NULL;

	position = Tools_Index_GetTile(unit->originEncoded);
	distance = g_table_unitInfo[unit->o.type].fireDistance << 8;

	for (const Structure *s = Structure_FindFirst(&find, HOUSE_INVALID, STRUCTURE_INVALID);
			s != NULL;
			s = Structure_FindNext(&find)) {
		tile32 curPosition;
		uint16 priority;

		if (Structure_SharesPoolElement(s->o.type))
			continue;

		if (mode != 0 && mode != 4) {
			if (mode == 1) {
				if (!Unit_StructureInRange(unit, s, distance)) continue;
			} else {
				if (mode != 2) continue;

				curPosition.x = s->o.position.x + g_table_structure_layoutTileDiff[g_table_structureInfo[s->o.type].layout].x;
				curPosition.y = s->o.position.y + g_table_structure_layoutTileDiff[g_table_structureInfo[s->o.type].layout].y;
				if (Tile_GetDistance(position, curPosition) > distance * 2) continue;
			}
		}

		priority = Unit_GetTargetStructurePriority(unit, s);

		if (priority >= bestPriority) {
			best = s;
			bestPriority = priority;
		}
	}

	if (bestPriority == 0) return NULL;

	return best;
}

/**
 * Get the score of entering this tile from a direction.
 *
 * @param unit The Unit to operate on.
 * @param packed The packed tile.
 * @param direction The direction entering this tile from.
 * @return 256 if tile is not accessable, -1 when it is an accessable structure,
 *   or a score to enter the tile otherwise.
 */
int16 Unit_GetTileEnterScore(Unit *unit, uint16 packed, uint16 orient8)
{
	const UnitInfo *ui;
	Unit *u;
	Structure *s;
	uint16 type;
	uint16 res;

	if (unit == NULL) return 0;

	ui = &g_table_unitInfo[unit->o.type];

	if (!Map_IsValidPosition(packed) && ui->movementType != MOVEMENT_WINGER) return 256;

	u = Unit_Get_ByPackedTile(packed);
	if (u != NULL && u != unit && unit->o.type != UNIT_SANDWORM) {
		if (unit->o.type == UNIT_SABOTEUR && unit->targetMove == Tools_Index_Encode(u->o.index, IT_UNIT)) return 0;

		if (House_AreAllied(Unit_GetHouseID(u), Unit_GetHouseID(unit))) return 256;
		if (g_table_unitInfo[u->o.type].movementType != MOVEMENT_FOOT || (ui->movementType != MOVEMENT_TRACKED && ui->movementType != MOVEMENT_HARVESTER)) return 256;
	}

	s = Structure_Get_ByPackedTile(packed);
	if (s != NULL) {
		res = Unit_IsValidMovementIntoStructure(unit, s);
		if (res == 0) return 256;
		return -res;
	}

	type = Map_GetLandscapeType(packed);

	if (g_dune2_enhanced) {
		res = g_table_landscapeInfo[type].movementSpeed[ui->movementType] * ui->movingSpeedFactor / 256;
	} else {
		res = g_table_landscapeInfo[type].movementSpeed[ui->movementType];
	}

	if (unit->o.type == UNIT_SABOTEUR && type == LST_WALL) {
		if (!House_AreAllied(g_map[packed].houseID, Unit_GetHouseID(unit))) res = 255;
	}

	if (res == 0) return 256;

	/* Check if the unit is travelling diagonally. */
	if ((orient8 & 1) != 0) {
		res -= res / 4 + res / 8;
	}

	/* 'Invert' the speed to get a rough estimate of the time taken. */
	res ^= 0xFF;

	return (int16)res;
}

/**
 * Gets the best target for the given unit.
 *
 * @param unit The Unit to get the best target for.
 * @param mode How to determine the best target.
 * @return The encoded index of the best target or 0 if none found.
 */
uint16 Unit_FindBestTargetEncoded(Unit *unit, uint16 mode)
{
	const Structure *s;
	Unit *target;

	if (unit == NULL) return 0;

	/* A patrolling ornithopter only goes for what comes into its area. */
	{
		uint16_t encoded;

		if (Airwing_OverrideTarget(unit, &encoded)) return encoded;
	}

	s = NULL;

	if (mode == 4) {
		s = Unit_FindBestTargetStructure(unit, mode);

		if (s != NULL) return Tools_Index_Encode(s->o.index, IT_STRUCTURE);

		target = Unit_FindBestTargetUnit(unit, mode);

		if (target == NULL) return 0;
		return Tools_Index_Encode(target->o.index, IT_UNIT);
	}

	target = Unit_FindBestTargetUnit(unit, mode);

	if (unit->o.type != UNIT_DEVIATOR) s = Unit_FindBestTargetStructure(unit, mode);

	if (target != NULL && s != NULL) {
		uint16 priority;

		priority = Unit_GetTargetUnitPriority(unit, target);

		if (Unit_GetTargetStructurePriority(unit, s) >= priority) return Tools_Index_Encode(s->o.index, IT_STRUCTURE);
		return Tools_Index_Encode(target->o.index, IT_UNIT);
	}

	if (target != NULL) return Tools_Index_Encode(target->o.index, IT_UNIT);
	if (s != NULL) return Tools_Index_Encode(s->o.index, IT_STRUCTURE);

	return 0;
}

/**
 * Check if the Unit belonged the the current human, and do some extra tasks.
 *
 * @param unit The Unit to operate on.
 */
void Unit_RemovePlayer(Unit *unit)
{
	if (unit == NULL) return;
	if (!unit->o.flags.s.allocated) return;

	unit->o.flags.s.allocated = false;
	UnitAI_DetachFromSquad(unit);
	Unit_RemoveFromTeam(unit);

	if (!Unit_IsSelected(unit))
		return;

	Unit_Unselect(unit);

	if ((g_selectionType == SELECTIONTYPE_TARGET) && !Unit_AnySelected()) {
		g_unitActive = NULL;
		g_activeAction = 0xFFFF;

		GUI_ChangeSelectionType(SELECTIONTYPE_STRUCTURE);
	}
}

/**
 * Update the map around the Unit depending on the type (entering tile, leaving, staying).
 * @param type The type of action on the map.
 * @param unit The Unit doing the action.
 */
void Unit_UpdateMap(uint16 type, Unit *unit)
{
	const UnitInfo *ui;
	tile32 position;
	uint16 packed;
	Tile *t;
	uint16 radius;

	if (unit == NULL || unit->o.flags.s.isNotOnMap || !unit->o.flags.s.used) return;

	ui = &g_table_unitInfo[unit->o.type];

	if (ui->movementType == MOVEMENT_WINGER) {
		Map_UpdateAround(g_table_unitInfo[unit->o.type].dimension, unit->o.position, unit, g_functions[0][type]);
		return;
	}

	position = unit->o.position;
	packed = Tile_PackTile(position);
	t = &g_map[packed];

	if ((g_mapVisible[packed].fogOverlayBits != 0xF) || (unit->o.houseID == g_playerHouseID)) {
		Unit_HouseUnitCount_Add(unit, g_playerHouseID);
	} else {
		Unit_HouseUnitCount_Remove(unit);
	}

	if (type == 1) {
		if (unit->o.type != UNIT_SANDWORM) {
			Tile_RemoveFogInRadius(House_GetAllies(Unit_GetHouseID(unit)),
					UNVEILCAUSE_UNIT_UPDATE, position, Unit_GetFogUncoverRadius(unit->o.type, g_table_unitInfo[unit->o.type].o.fogUncoverRadius));
		}

		if (Object_GetByPackedTile(packed) == NULL) {
			t->index = unit->o.index + 1;
			t->hasUnit = true;
		}
	}

	radius = ui->dimension + 3;

	if (unit->o.flags.s.bulletIsBig || unit->o.flags.s.isSmoking || (unit->o.type == UNIT_HARVESTER && unit->actionID == ACTION_HARVEST)) radius = 33;

	Map_UpdateAround(radius, position, unit, g_functions[1][type]);

	if (unit->o.type != UNIT_HARVESTER) return;

	/* The harvester is the only 2x1 unit, so also update tiles in behind us. */
	Map_UpdateAround(radius, unit->targetPreLast, unit, g_functions[1][type]);
	Map_UpdateAround(radius, unit->targetLast, unit, g_functions[1][type]);
}

/**
 * Removes the Unit from the given packed tile.
 *
 * @param unit The Unit to remove.
 * @param packed The packed tile.
 */
void Unit_RemoveFromTile(Unit *unit, uint16 packed)
{
	Tile *t = &g_map[packed];

	if (t->hasUnit && Unit_Get_ByPackedTile(packed) == unit && (packed != Tile_PackTile(unit->currentDestination) || unit->o.flags.s.bulletIsBig)) {
		t->index = 0;
		t->hasUnit = false;
	}
}

void Unit_AddToTile(Unit *unit, uint16 packed)
{
	Map_UnveilTile(Unit_GetHouseID(unit), UNVEILCAUSE_UNIT_UPDATE, packed);
}

/**
 * Get the priority a target structure has for a given unit. The higher the value,
 *  the more serious it should look at the target.
 *
 * @param unit The unit looking at a target.
 * @param target The structure to look at.
 * @return The priority of the target.
 */
uint16 Unit_GetTargetStructurePriority(Unit *unit, const Structure *target)
{
	const StructureInfo *si;
	uint16 priority;
	uint16 distance;

	if (unit == NULL || target == NULL) return 0;

	if (House_AreAllied(Unit_GetHouseID(unit), target->o.houseID)) return 0;
	if ((target->o.seenByHouses & (1 << Unit_GetHouseID(unit))) == 0) return 0;

	si = &g_table_structureInfo[target->o.type];
	priority = si->o.priorityBuild + si->o.priorityTarget;
	distance = Tile_GetDistanceRoundedUp(unit->o.position, target->o.position);
	if (distance != 0) priority /= distance;

	return min(priority, 32000);
}

void
Unit_Server_LaunchHouseMissile(House *h, uint16 packed)
{
	Unit *u = Unit_Get_ByIndex(h->houseMissileID);
	const enum UnitType type = u->o.type;
	tile32 tile;

	tile = Tile_UnpackTile(packed);
	/* Death Hand: a little more accurate than the original (scatter 160), a little
	 * less than it was made (110).  Two of them on a map were too deadly.
	 */
	tile = Tile_MoveByRandom(tile, g_replicaMode ? 140 : 160, false);
	packed = Tile_PackTile(tile);
	uint16 encoded = Tools_Index_Encode(packed, IT_TILE);

	Unit_Free(u);

	Unit_CreateBullet(h->palacePosition, type, h->index, 500, encoded);

	/* ENHANCEMENT -- In Dune II, you only hear "Missile launched" if
	 * you let the timer run out.  Note: you actually get one second
	 * to choose a target after the narrator says "Missile launched".
	 *
	 * ENHANCEMENT -- allied AI can launch deathhand missiles.
	 */
	enum HouseFlag allies = House_GetAllies(h->index);
	enum HouseFlag enemies = FLAG_HOUSE_ALL & (~allies);

	if (!(enhancement_play_additional_voices && h->houseMissileCountdown > 1))
		allies &= ~(1 << h->index);

	Server_Send_PlayVoice(allies, VOICE_MISSILE_LAUNCHED);
	Server_Send_PlayVoice(enemies, VOICE_WARNING_MISSILE_APPROACHING);

	h->houseMissileID = UNIT_INDEX_INVALID;
	h->houseMissileCountdown = 0;
}

void
Unit_HouseUnitCount_Remove(Unit *u)
{
	assert(u != NULL);

	/* ENHANCEMENT -- In the original game, seenByHouses was only
	 * cleared for houses in the find array, potentially allowing
	 * Fremen to target hidden units.
	 */
	u->o.seenByHouses = 0;
}

/**
 * This unit is about to appear on the map. So add it from the house
 *  statistics about allies/enemies, and do some other logic.
 * @param unit The unit to add.
 * @param houseID The house registering the add.
 */
static void
Unit_Server_HouseUnitCount_Add(Unit *unit, enum HouseType houseID)
{

	const UnitInfo *ui;
	uint16 houseIDBit;
	House *h;

	if (unit == NULL) return;

	ui = &g_table_unitInfo[unit->o.type];
	h = House_Get_ByIndex(houseID);

	if (unit->o.type != UNIT_SANDWORM) {
		houseIDBit = House_GetAllies(houseID);
	} else {
		houseIDBit = (1 << houseID);
	}

	if ((unit->o.seenByHouses & houseIDBit) != 0 && h->flags.isAIActive) {
		unit->o.seenByHouses |= houseIDBit;
		return;
	}

	if (!ui->flags.isNormalUnit && unit->o.type != UNIT_SANDWORM) {
		return;
	}

	if (ui->movementType != MOVEMENT_WINGER) {
		if (!House_AreAllied(houseID, Unit_GetHouseID(unit))) {
			h->flags.isAIActive = true;
			House_Get_ByIndex(Unit_GetHouseID(unit))->flags.isAIActive = true;
		}
	}

	if ((g_host_type != HOSTTYPE_NONE)
	 || (g_host_type == HOSTTYPE_NONE
		 && houseID == g_playerHouseID
		 && g_selectionType != SELECTIONTYPE_MENTAT)) {
		bool playBattleMusic = false;
		enum VoiceID feedbackID = VOICE_INVALID;

		if (unit->o.type == UNIT_SANDWORM) {
			if (h->timerSandwormAttack == 0
					&& (g_host_type == HOSTTYPE_NONE
						|| !House_AreAllied(houseID, Unit_GetHouseID(unit)))) {
				playBattleMusic = true;
				feedbackID = VOICE_WARNING_WORM_SIGN;

				if (g_gameConfig.language == LANGUAGE_ENGLISH) {
					GUI_DisplayHint(houseID,
							STR_HINT_WARNING_SANDWORMS_SHAIHULUD_ROAM_DUNE_DEVOURING_ANYTHING_ON_THE_SAND,
							SHAPE_SANDWORM);
				}

				h->timerSandwormAttack = 8;
			}
		} else if (!House_AreAllied(houseID, Unit_GetHouseID(unit))) {
			Team *t;

			if (h->timerUnitAttack == 0) {
				playBattleMusic = true;

				if (unit->o.type == UNIT_SABOTEUR) {
					feedbackID = VOICE_WARNING_SABOTEUR_APPROACHING;
				} else {
					if (g_scenarioID < 3) {
						PoolFindStruct find;

						const Structure *s = Structure_FindFirst(&find, houseID, STRUCTURE_CONSTRUCTION_YARD);
						if (s != NULL) {
							/* ENHANCEMENT -- Dune2's calculation for the direction is cruder than it needs to be. */
							if (enhancement_fix_enemy_approach_direction_warning) {
								const uint8 orient16 = Orientation_256To16(Tile_GetDirection(s->o.position, unit->o.position));
								const uint8 orient4 = ((orient16 + 1) & 0xF) / 4;

								feedbackID = VOICE_WARNING_ENEMY_UNIT_APPROACHING_FROM_THE_NORTH + orient4;
							} else {
								const uint8 orient8 = Orientation_256To8(Tile_GetDirection(s->o.position, unit->o.position));
								const uint8 orient4 = ((orient8 + 1) & 0x7) / 2;

								feedbackID = VOICE_WARNING_ENEMY_UNIT_APPROACHING_FROM_THE_NORTH + orient4;
							}
						} else {
							feedbackID = VOICE_WARNING_ENEMY_UNIT_APPROACHING;
						}
					} else {
						feedbackID = VOICE_WARNING_HARKONNEN_UNIT_APPROACHING + unit->o.houseID;
					}
				}

				h->timerUnitAttack = 8;
			}

			t = Team_Get_ByIndex(unit->team);
			if (t != NULL) t->script.variables[4] = 1;
		}

		if (playBattleMusic)
			Server_Send_PlayBattleMusic(1 << houseID);

		if (feedbackID != VOICE_INVALID)
			Server_Send_PlayVoice(1 << houseID, feedbackID);
	}

	if (!House_AreAllied(houseID, unit->o.houseID) && unit->actionID == ACTION_AMBUSH)
		Unit_Server_SetAction(unit, ACTION_HUNT);

	if (g_host_type == HOSTTYPE_NONE) {
		if (House_AreAllied(unit->o.houseID, g_playerHouseID)) {
			unit->o.seenByHouses = 0xFF;
		} else {
			unit->o.seenByHouses |= houseIDBit;
		}
	} else {
		unit->o.seenByHouses |= House_GetAllies(houseID) | House_GetAIs();
	}
}

static void
Unit_Client_HouseUnitCount_Add(Unit *unit, enum HouseType houseID)
{
	unit->o.seenByHouses |= (1 << houseID);
}

void
Unit_HouseUnitCount_Add(Unit *unit, uint8 houseID)
{
	if (g_host_type != HOSTTYPE_DEDICATED_CLIENT) {
		Unit_Server_HouseUnitCount_Add(unit, houseID);
	} else {
		Unit_Client_HouseUnitCount_Add(unit, houseID);
	}
}

/* Replica: a harvester costs players 100 more than it costs the computer. */
uint16
Unit_GetPrice(enum HouseType houseID, enum UnitType unitType)
{
	const uint16 price = g_table_unitInfo[unitType].o.buildCredits;

	return (g_replicaMode && unitType == UNIT_HARVESTER && House_IsHuman(houseID)) ? price + 100 : price;
}

/* Replica: the CHOAM's frigates belong to nobody's war, so players can't fire at them. */
bool
Unit_IsOffLimits(enum HouseType houseID, const Unit *target)
{
	return g_replicaMode && target != NULL && target->o.type == UNIT_FRIGATE && House_IsHuman(houseID);
}

#define SCOUT_SIGHT 8    /* Tiles: trikes. */
#define QUAD_SIGHT 5

/* The furthest any unit but the raider trike sees: it sees further than all of them. */
static uint16
Unit_GetLongestSight(void)
{
	uint16 longest = 0;

	for (enum UnitType i = UNIT_CARRYALL; i < UNIT_MAX; i++) {
		if (i != UNIT_RAIDER_TRIKE)
			longest = max(longest, Unit_GetSight(i));
	}

	return longest;
}

/* How far a unit sees, in tiles.  Replica: trikes see far, and quads further than most. */
uint16
Unit_GetSight(enum UnitType unitType)
{
	if (g_replicaMode && unitType == UNIT_RAIDER_TRIKE)
		return Unit_GetLongestSight() + 1;

	if (g_replicaMode && unitType == UNIT_TRIKE)
		return SCOUT_SIGHT;

	if (g_replicaMode && unitType == UNIT_QUAD)
		return QUAD_SIGHT;

	return g_table_unitInfo[unitType].o.fogUncoverRadius;
}

uint16
Unit_GetFogUncoverRadius(enum UnitType unitType, uint16 fogUncoverRadius)
{
	if (g_replicaMode && (unitType == UNIT_TRIKE || unitType == UNIT_RAIDER_TRIKE || unitType == UNIT_QUAD)) {
		/* Tile_RefreshFogInRadius rounds to whole tiles: at night that must not lose the difference. */
		const float scale = DayNight_VisionScale();
		const uint16 other = (unitType == UNIT_RAIDER_TRIKE)
			? Unit_GetLongestSight() : g_table_unitInfo[UNIT_TANK].o.fogUncoverRadius;
		const int least = (int)(other * scale + 0.5f);
		uint16 radius = Unit_GetSight(unitType);

		while ((int)(radius * scale + 0.5f) <= least)
			radius++;

		return radius;
	}

	if (enhancement_extend_sight_range) {
		switch(unitType)
		{
			case UNIT_TRIKE:
			case UNIT_QUAD:
			case UNIT_RAIDER_TRIKE:
				return 4;
			default:
				return fogUncoverRadius;
		}
	}

	return fogUncoverRadius;
}
