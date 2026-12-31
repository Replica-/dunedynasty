/** @file src/patrol.c Replica: the player's Area Guard and Patrol orders for ground units.
 *
 * Area Guard is the game's own action, which only the computer's units had: the unit goes
 * for enemies that come near its post.  When the game's script lets go of the order, after
 * a fight say, it is given again here, and the unit goes back to its post.
 *
 * Patrol sends a unit back and forth between where it was and the place the player picked.
 * It attacks what comes into range on the way, and then goes on with its round.
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "enum_string.h"
#include "os/math.h"

#include "patrol.h"

#include "airwing.h"
#include "sprites.h"
#include "house.h"
#include "gui/gui.h"
#include "gui/widget.h"
#include "map.h"
#include "net/client.h"
#include "opendune.h"
#include "pool/pool.h"
#include "pool/pool_unit.h"
#include "replicamode.h"
#include "scenario.h"
#include "structure.h"
#include "tile.h"
#include "timer/timer.h"
#include "tools/coord.h"
#include "tools/encoded_index.h"
#include "unit.h"
#include "video/video_a5.h"

#define TICK_INTERVAL 15        /* Game ticks between two looks at the units. */
#define LEASH 3                 /* Tiles beyond its range: it follows a target no further from where the fight began. */
#define GIVE_UP_TICKS (60 * 10) /* A target it can't get into range of is let go after this. */
#define RETRY_TICKS 60          /* The way is blocked: it waits this long before trying again... */
#define MAX_TRIES 3             /* ... and turns round after this many tries. */

bool g_debugTestPatrol = false;

typedef struct Order {
	uint8 action;               /* ACTION_PATROL, ACTION_AREA_GUARD, or ACTION_INVALID for none. */
	uint8 houseID;              /* Whose unit it was. */
	bool outbound;              /* Going to the place picked, not back to where it was. */
	uint16 post;                /* Packed tile: where it was. */
	uint16 goal;                /* Packed tile: the place picked. */

	/* Not saved. */
	bool sent;                  /* On its way to one of the two ends. */
	int tries;
	int64_t wait;
	uint16 target;              /* Encoded: what it is fighting. */
	tile32 fightStart;
	int64_t lastInRange;
} Order;

static Order s_order[UNIT_INDEX_MAX];
static int64_t s_nextTick;

/*--------------------------------------------------------------*/

bool
Patrol_HasExtraOrders(const Unit *u)
{
	if (!g_replicaMode || u == NULL)
		return false;

	const UnitInfo *ui = &g_table_unitInfo[u->o.type];

	return ui->flags.isNormalUnit && ui->bulletType != UNIT_INVALID && ui->movementType != MOVEMENT_WINGER
		&& ui->o.actionsPlayer[0] == ACTION_ATTACK;
}

int
Patrol_GetOrders(const Unit *u, enum UnitActionType orders[MAX_UNIT_ORDERS])
{
	const uint16 *actions = g_table_unitInfo[u->o.type].o.actionsPlayer;

	for (int i = 0; i < 4; i++)
		orders[i] = actions[i];

	if (!Patrol_HasExtraOrders(u))
		return 4;

	orders[4] = ACTION_AREA_GUARD;
	orders[5] = ACTION_PATROL;
	return 6;
}

enum UnitActionType
Patrol_SimilarOrder(const Unit *u, enum UnitActionType action)
{
	if (Patrol_HasExtraOrders(u)) {
		if (action == ACTION_AREA_GUARD || action == ACTION_PATROL)
			return action;
	} else if (action == ACTION_PATROL) {
		/* An ornithopter's patrol is a circle over the place. */
		return Airwing_ActionNeedsTarget(u, ACTION_AREA_GUARD) ? ACTION_AREA_GUARD : ACTION_INVALID;
	}

	return Unit_GetSimilarAction(g_table_unitInfo[u->o.type].o.actionsPlayer, action);
}

uint16
Patrol_OrderSound(enum UnitActionType action)
{
	return g_table_actionInfo[(action == ACTION_PATROL) ? ACTION_MOVE : action].soundID;
}

/* The unit's order, or NULL if it has none, or the unit it was given to is gone. */
static Order *
Patrol_Get(const Unit *u)
{
	if (u == NULL || u->o.index >= UNIT_INDEX_MAX)
		return NULL;

	Order *o = &s_order[u->o.index];

	if (o->houseID != u->o.houseID || !u->o.flags.s.used
			|| (o->action != ACTION_PATROL && o->action != ACTION_AREA_GUARD))
		return NULL;

	return o;
}

enum UnitActionType
Patrol_CurrentOrder(const Unit *u)
{
	const Order *o = Patrol_Get(u);

	return (o == NULL) ? ACTION_INVALID : o->action;
}

void
Patrol_Clear(const Unit *u)
{
	if (u != NULL && u->o.index < UNIT_INDEX_MAX)
		s_order[u->o.index].action = ACTION_INVALID;
}

void
Patrol_ClearAll(void)
{
	for (int i = 0; i < UNIT_INDEX_MAX; i++)
		s_order[i].action = ACTION_INVALID;

	s_nextTick = 0;
}

static Order *
Patrol_New(const Unit *u, enum UnitActionType action)
{
	Order *o = &s_order[u->o.index];

	memset(o, 0, sizeof(*o));
	o->action = action;
	o->houseID = u->o.houseID;
	/* On the move, that is the tile it is about to reach. */
	o->post = Tile_PackTile(Unit_IsMoving(u) ? u->currentDestination : u->o.position);
	o->goal = o->post;
	return o;
}

void
Patrol_StartAreaGuard(Unit *u)
{
	if (!Patrol_HasExtraOrders(u))
		return;

	const Order *o = Patrol_New(u, ACTION_AREA_GUARD);

	u->originEncoded = Tools_Index_Encode(o->post, IT_TILE);
	Unit_Server_SetAction(u, ACTION_AREA_GUARD);
}

void
Patrol_Start(Unit *u, uint16 encoded)
{
	if (!Patrol_HasExtraOrders(u) || !Tools_Index_IsValid(encoded))
		return;

	Order *o = Patrol_New(u, ACTION_PATROL);

	o->goal = Tools_Index_GetPackedTile(encoded);
	o->outbound = true;
	u->permanentFollow = false;
	u->detonateAtTarget = false;
	s_nextTick = 0;     /* Off at once. */
}

/*--------------------------------------------------------------*/

/* A tile, never the unit or building that happens to be on it, as Unit_SetDestination would. */
static void
Patrol_SendTo(Unit *u, uint16 packed)
{
	u->targetAttack = 0;
	u->targetMove = Tools_Index_Encode(packed, IT_TILE);
	u->route[0] = 0xFF;
	Unit_Server_SetAction(u, ACTION_MOVE);
}

static void
Patrol_StopFight(Order *o, Unit *u)
{
	o->target = 0;
	o->sent = false;
	o->tries = 0;
	u->targetAttack = 0;
	u->targetMove = 0;
	u->route[0] = 0xFF;
}

/* Returns true while there is something to fight. */
static bool
Patrol_Fight(Order *o, Unit *u)
{
	const int range = g_table_unitInfo[u->o.type].fireDistance * 256;

	if (o->target != 0) {
		const Unit *enemy = Tools_Index_GetUnit(o->target);

		if (Tools_Index_IsValid(o->target)
				&& !(enemy != NULL && (enemy->o.flags.s.isNotOnMap || enemy->actionID == ACTION_DIE || House_AreAllied(Unit_GetHouseID(enemy), Unit_GetHouseID(u))))) {
			const tile32 there = Tools_Index_GetTile(o->target);

			if (Tile_GetDistance(u->o.position, there) <= range + 128)
				o->lastInRange = g_timerGame;

			if (Tile_GetDistance(o->fightStart, there) <= range + LEASH * 256 && g_timerGame - o->lastInRange < GIVE_UP_TICKS) {
				if (u->actionID != ACTION_ATTACK && u->nextActionID != ACTION_ATTACK)
					Unit_Server_SetAction(u, ACTION_ATTACK);
				Unit_SetTarget(u, o->target);
				return true;
			}
		}

		Patrol_StopFight(o, u);
	}

	const uint16 target = Unit_FindBestTargetEncoded(u, 1);

	if (target == 0 || !Tools_Index_IsValid(target))
		return false;

	o->target = target;
	o->fightStart = u->o.position;
	o->lastInRange = g_timerGame;
	u->targetAttack = 0;
	u->targetMove = 0;
	u->route[0] = 0xFF;
	Unit_Server_SetAction(u, ACTION_ATTACK);
	Unit_SetTarget(u, target);
	return true;
}

static void
Patrol_TickPatrol(Order *o, Unit *u)
{
	if (Patrol_Fight(o, u))
		return;

	const uint16 there = o->outbound ? o->goal : o->post;

	if (o->sent) {
		const uint16 here = Tile_PackTile(u->o.position);

		if (Unit_IsMoving(u) || (u->targetMove != 0 && here != there))
			return;

		o->sent = false;

		/* As near as it gets counts: others may be standing there. */
		if (Tile_GetDistancePacked(here, there) <= 2 || ++o->tries >= MAX_TRIES) {
			o->outbound = !o->outbound;
			o->tries = 0;
		} else {
			o->wait = g_timerGame + RETRY_TICKS;
		}
		return;
	}

	if (g_timerGame < o->wait && o->wait - g_timerGame <= RETRY_TICKS)
		return;

	Patrol_SendTo(u, there);
	o->sent = true;
}

static void
Patrol_TickAreaGuard(const Order *o, Unit *u)
{
	if (Unit_IsMoving(u) || u->nextActionID != ACTION_INVALID || u->targetMove != 0)
		return;

	/* The script is after something. */
	if (u->actionID == ACTION_AREA_GUARD && u->targetAttack != 0 && Tools_Index_IsValid(u->targetAttack))
		return;

	u->originEncoded = Tools_Index_Encode(o->post, IT_TILE);

	if (Tile_GetDistancePacked(Tile_PackTile(u->o.position), o->post) > 1 && Unit_FindBestTargetEncoded(u, 2) == 0) {
		Patrol_SendTo(u, o->post);
	} else if (u->actionID != ACTION_AREA_GUARD) {
		Unit_Server_SetAction(u, ACTION_AREA_GUARD);
	}
}

void
Patrol_Tick(void)
{
	/* The timer starts again with each game. */
	if (g_timerGame < s_nextTick && s_nextTick - g_timerGame <= TICK_INTERVAL)
		return;

	s_nextTick = g_timerGame + TICK_INTERVAL;

	if (!g_replicaMode)
		return;

	PoolFindStruct find;

	for (Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID); u != NULL; u = Unit_FindNext(&find)) {
		Order *o = Patrol_Get(u);

		if (o == NULL)
			continue;

		if (u->actionID == ACTION_DIE || u->actionID == ACTION_DESTRUCT) {
			o->action = ACTION_INVALID;
			continue;
		}

		/* Being carried or repaired, or fighting for a deviator: it goes on afterwards. */
		if (u->o.flags.s.isNotOnMap || Unit_GetHouseID(u) != o->houseID)
			continue;

		if (o->action == ACTION_PATROL) {
			Patrol_TickPatrol(o, u);
		} else {
			Patrol_TickAreaGuard(o, u);
		}
	}
}

/*--------------------------------------------------------------*/

#define SAVED_VALUES 6

bool
Patrol_Save(FILE *fp)
{
	PoolFindStruct find;

	for (const Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID); u != NULL; u = Unit_FindNext(&find)) {
		const Order *o = Patrol_Get(u);

		if (o == NULL)
			continue;

		const uint16 v[SAVED_VALUES] = { u->o.index, o->action, o->houseID, o->outbound, o->post, o->goal };

		for (int i = 0; i < SAVED_VALUES; i++) {
			const uint8 b[2] = { v[i] & 0xFF, v[i] >> 8 };

			if (fwrite(b, 1, 2, fp) != 2)
				return false;
		}
	}

	return true;
}

bool
Patrol_Load(FILE *fp, uint32 length)
{
	if (length % (SAVED_VALUES * 2) != 0)
		return false;

	for (; length > 0; length -= SAVED_VALUES * 2) {
		uint16 v[SAVED_VALUES];

		for (int i = 0; i < SAVED_VALUES; i++) {
			uint8 b[2];

			if (fread(b, 1, 2, fp) != 2)
				return false;

			v[i] = b[0] | (b[1] << 8);
		}

		if (v[0] >= UNIT_INDEX_MAX || v[4] >= MAP_SIZE_MAX * MAP_SIZE_MAX || v[5] >= MAP_SIZE_MAX * MAP_SIZE_MAX)
			return false;

		Order *o = &s_order[v[0]];

		memset(o, 0, sizeof(*o));
		o->action = v[1];
		o->houseID = v[2];
		o->outbound = (v[3] != 0);
		o->post = v[4];
		o->goal = v[5];
	}

	return true;
}

/*--------------------------------------------------------------*/

/* --test-patrol: a tank and a soldier patrol, and a tank is on area guard.  When the tank
 * has been back once, an enemy is put next to its way, and one near the other tank's post.
 * Both must be shot, and then the patrol must go on, and the guard be back at its post.
 */
#define PATROL_LENGTH 8
#define SOLDIER_LENGTH 4        /* On foot it is slow. */

static void
Patrol_Log(const char *fmt, ...)
{
	FILE *log = fopen("patrol_test.log", "a");
	va_list ap;

	if (log == NULL)
		return;

	va_start(ap, fmt);
	vfprintf(log, fmt, ap);
	va_end(ap);
	fputc('\n', log);
	fclose(log);
}

static void
Patrol_TestFail(const char *what)
{
	Patrol_Log("FAIL: %s", what);
	exit(1);
}

/* A free strip of ground, three tiles high, that isn't within a few rows of the last one. */
static uint16
Patrol_TestStrip(int *lastY)
{
	const MapInfo *mapInfo = &g_mapInfos[g_scenario.mapScale];

	for (int y = *lastY + 5; y < mapInfo->minY + mapInfo->sizeY - 4; y++) {
		for (int x = mapInfo->minX + 2; x < mapInfo->minX + mapInfo->sizeX - PATROL_LENGTH - 3; x++) {
			bool ok = true;

			for (int k = 0; k < 3 * (PATROL_LENGTH + 1) && ok; k++) {
				const uint16 packed = Tile_PackXY(x + k / 3, y + k % 3);
				const enum LandscapeType lst = Map_GetLandscapeType(packed);

				ok = !g_map[packed].hasStructure && Unit_Get_ByPackedTile(packed) == NULL
					&& (lst == LST_NORMAL_SAND || lst == LST_ENTIRELY_ROCK || lst == LST_MOSTLY_ROCK || lst == LST_ENTIRELY_DUNE || lst == LST_PARTIAL_DUNE || lst == LST_PARTIAL_ROCK || lst == LST_SPICE);
			}

			if (ok) {
				*lastY = y;
				return Tile_PackXY(x, y);
			}
		}
	}

	Patrol_TestFail("no room to test on");
	return 0;
}

static Unit *
Patrol_TestUnit(enum UnitType type, enum HouseType houseID, uint16 packed)
{
	Unit *u = Unit_Create(UNIT_INDEX_INVALID, type, houseID, Tile_Center(Tile_UnpackTile(packed)), 0);

	if (u == NULL)
		Patrol_TestFail("could not make a unit");

	u->o.seenByHouses = 0xFF;
	Unit_Server_SetAction(u, ACTION_GUARD);
	return u;
}

void
Patrol_DebugTest(void)
{
	static int stage = 0;
	static int64_t start, nextLog;
	static uint16 post, goal, guardPost;
	static uint16 index[3], enemy[2];
	static int turns[2], turnsAtKill = -1;
	static bool outbound[2], left, shot, killed[2];

	if (stage == 0) {
		PoolFindStruct find;

		for (Unit *w = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_SANDWORM); w != NULL; w = Unit_FindNext(&find))
			Unit_Remove(w);

		int lastY = g_mapInfos[g_scenario.mapScale].minY - 4;

		post = Patrol_TestStrip(&lastY);
		goal = post + PATROL_LENGTH;
		index[0] = Patrol_TestUnit(UNIT_TANK, g_playerHouseID, post)->o.index;
		index[1] = Patrol_TestUnit(UNIT_SOLDIER, g_playerHouseID, post + 2 * MAP_SIZE_MAX)->o.index;
		guardPost = Patrol_TestStrip(&lastY) + MAP_SIZE_MAX;
		index[2] = Patrol_TestUnit(UNIT_TANK, g_playerHouseID, guardPost)->o.index;

		Unit_Get_ByIndex(index[1])->o.hitpoints = 200;      /* It has to live through the fight. */

		/* Harvesters have no use for them. */
		Unit *harvester = Patrol_TestUnit(UNIT_HARVESTER, g_playerHouseID, guardPost + PATROL_LENGTH);

		if (Patrol_HasExtraOrders(harvester) || !Patrol_HasExtraOrders(Unit_Get_ByIndex(index[0])))
			Patrol_TestFail("the wrong units have the orders");
		Unit_Remove(harvester);

		Client_Send_IssueUnitAction(ACTION_PATROL, Tools_Index_Encode(goal, IT_TILE), &Unit_Get_ByIndex(index[0])->o);
		Client_Send_IssueUnitAction(ACTION_PATROL, Tools_Index_Encode(post + 2 * MAP_SIZE_MAX + SOLDIER_LENGTH, IT_TILE), &Unit_Get_ByIndex(index[1])->o);

		/* The buttons: Area Guard acts at once, Patrol asks for a place first. */
		Unit_UnselectAll();
		Unit_Select(Unit_Get_ByIndex(index[2]));
		GUI_ChangeSelectionType(SELECTIONTYPE_UNIT);
		GUI_Widget_TextButton_Click(GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 12));
		if (g_selectionType != SELECTIONTYPE_UNIT)
			Patrol_TestFail("Area Guard asks for a place");
		Unit_UnselectAll();
		Unit_Select(Unit_Get_ByIndex(index[0]));
		GUI_Widget_TextButton_Click(GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 13));
		if (g_selectionType != SELECTIONTYPE_TARGET || g_activeAction != ACTION_PATROL)
			Patrol_TestFail("Patrol does not ask for a place");
		g_activeAction = 0xFFFF;
		GUI_ChangeSelectionType(SELECTIONTYPE_UNIT);
		Patrol_Log("sight: quad %d, trike %d, raider trike %d, tank %d", Unit_GetSight(UNIT_QUAD), Unit_GetSight(UNIT_TRIKE), Unit_GetSight(UNIT_RAIDER_TRIKE), Unit_GetSight(UNIT_TANK));
		Map_CentreViewport(TILE_SIZE * (Tile_GetPackedX(post) + 4), TILE_SIZE * Tile_GetPackedY(post));
		Patrol_Log("patrol %d,%d to %d,%d; guard at %d,%d", Tile_GetPackedX(post), Tile_GetPackedY(post),
				Tile_GetPackedX(goal), Tile_GetPackedY(goal), Tile_GetPackedX(guardPost), Tile_GetPackedY(guardPost));
		start = g_timerGame;
		outbound[0] = outbound[1] = true;
		stage = 1;
		return;
	}

	const uint16 ends[2][2] = { { post, goal }, { post + 2 * MAP_SIZE_MAX, post + 2 * MAP_SIZE_MAX + SOLDIER_LENGTH } };
	const Unit *u[3];

	for (int i = 0; i < 3; i++)
		u[i] = Unit_Get_ByIndex(index[i]);

	if (g_timerGame - start < 30)
		return;     /* The orders are on their way. */

	for (int i = 0; i < 3; i++) {
		if (Patrol_CurrentOrder(u[i]) != ((i < 2) ? ACTION_PATROL : ACTION_AREA_GUARD)) {
			Patrol_Log("unit %d: order %d, action %d, hitpoints %d", i, Patrol_CurrentOrder(u[i]), u[i]->actionID, u[i]->o.hitpoints);
			Patrol_TestFail("a unit lost its order");
		}
	}

	for (int i = 0; i < 2; i++) {
		if (s_order[index[i]].outbound != outbound[i]) {
			outbound[i] = !outbound[i];
			turns[i]++;
			Patrol_Log("t=%d: unit %d turns at %d,%d", (int)((g_timerGame - start) / 60), i, Tile_GetPosX(u[i]->o.position), Tile_GetPosY(u[i]->o.position));

			if (Tile_GetDistancePacked(Tile_PackTile(u[i]->o.position), ends[i][outbound[i] ? 0 : 1]) > 2)
				Patrol_TestFail("it turned too soon");
		}
	}

	const uint16 guardAt = Tile_PackTile(u[2]->o.position);

	if (guardAt != guardPost)
		left = true;

	if (g_timerGame >= nextLog) {
		nextLog = g_timerGame + 120;
		Patrol_Log("t=%d: tank %d,%d action %d target %04x; guard %d,%d action %d target %04x", (int)((g_timerGame - start) / 60),
				Tile_GetPosX(u[0]->o.position), Tile_GetPosY(u[0]->o.position), u[0]->actionID, u[0]->targetAttack,
				Tile_GetPackedX(guardAt), Tile_GetPackedY(guardAt), u[2]->actionID, u[2]->targetAttack);
	}

	if (stage == 1 && turns[0] >= 2 && Tile_GetPosX(u[0]->o.position) == Tile_GetPackedX(post) + 1) {
		const enum HouseType foe = (g_playerHouseID == HOUSE_HARKONNEN) ? HOUSE_ATREIDES : HOUSE_HARKONNEN;

		/* The orders survive a saved game. */
		const Order before = s_order[index[0]];
		FILE *fp = fopen("patrol_test.tmp", "wb+");

		if (fp == NULL || !Patrol_Save(fp))
			Patrol_TestFail("could not save");

		const long length = ftell(fp);

		rewind(fp);
		Patrol_ClearAll();
		if (!Patrol_Load(fp, length) || Patrol_CurrentOrder(u[2]) != ACTION_AREA_GUARD
				|| s_order[index[0]].post != before.post || s_order[index[0]].goal != before.goal || s_order[index[0]].outbound != before.outbound)
			Patrol_TestFail("the orders were not loaded as they were saved");
		fclose(fp);
		remove("patrol_test.tmp");

		enemy[0] = Patrol_TestUnit(UNIT_INFANTRY, foe, post + PATROL_LENGTH - 1 + MAP_SIZE_MAX)->o.index;
		enemy[1] = Patrol_TestUnit(UNIT_TRIKE, foe, guardPost + 6)->o.index;
		stage = 2;
	}

	if (stage == 2) {
		for (int i = 0; i < 2; i++) {
			const Unit *e = Unit_Get_ByIndex(enemy[i]);

			if (!killed[i] && (!e->o.flags.s.used || e->o.hitpoints == 0)) {
				killed[i] = true;
				Patrol_Log("t=%d: enemy %d is gone", (int)((g_timerGame - start) / 60), i);
				if (i == 0)
					turnsAtKill = turns[0];
			}
		}

		if (!shot && u[0]->actionID == ACTION_ATTACK) {
			shot = true;
			VideoA5_CaptureScreenshot();
		}

		if (killed[0] && killed[1] && turns[0] >= turnsAtKill + 2 && turns[1] >= 2 && left
				&& Tile_GetDistancePacked(guardAt, guardPost) <= 1 && u[2]->actionID == ACTION_AREA_GUARD) {
			Patrol_Log("PASS: tank turned %d times, soldier %d; the guard is back at its post", turns[0], turns[1]);
			exit(0);
		}
	}

	if (g_timerGame - start > 60 * 200)
		Patrol_TestFail("not done in 200 seconds");
}
