/** @file src/replicamode.c Original or Replica: which rules a game is played by. */

#include "replicamode.h"

#include "daynight.h"
#include "sandstorm.h"
#include "structure.h"
#include "unit.h"

bool g_replicaMode = true;

/* The numbers in g_table_unitInfo_original and g_table_structureInfo_original are those of
 * Replica.  A number that is neither was set by a campaign, and stays.
 */
#define PICK(field, replica, original) \
	do { \
		if ((field) == (g_replicaMode ? (original) : (replica))) \
			(field) = (g_replicaMode ? (replica) : (original)); \
	} while (0)

void
ReplicaMode_ApplyStats(void)
{
	StructureInfo *refinery = &g_table_structureInfo[STRUCTURE_REFINERY];
	UnitInfo *worm = &g_table_unitInfo[UNIT_SANDWORM];
	UnitInfo *carryall = &g_table_unitInfo[UNIT_CARRYALL];
	UnitInfo *thopter = &g_table_unitInfo[UNIT_ORNITHOPTER];

	PICK(refinery->o.buildCredits, 300, 400);

	PICK(worm->o.hitpoints, 500, 1000);
	PICK(worm->movingSpeedFactor, 7, 35);
	PICK(worm->turningSpeed, 2, 3);

	PICK(carryall->o.hitpoints, 130, 100);

	PICK(thopter->movingSpeedFactor, 115, 150);
	PICK(thopter->damage, 36, 50);
	PICK(thopter->o.actionsPlayer[0], ACTION_ATTACK, ACTION_STOP);
	PICK(thopter->o.actionsPlayer[1], ACTION_HUNT, ACTION_STOP);
	PICK(thopter->o.actionsPlayer[2], ACTION_AREA_GUARD, ACTION_STOP);
	PICK(thopter->o.actionsPlayer[3], ACTION_AREA_GUARD, ACTION_STOP);
	thopter->o.flags.tabSelectable = g_replicaMode;
}

void
ReplicaMode_Set(bool replica)
{
	g_replicaMode = replica;
	g_day_night = replica;
	g_sandstorms = replica;
	ReplicaMode_ApplyStats();
}

bool
ReplicaMode_Load(FILE *fp, uint32 length)
{
	uint8 replica;

	if (length != 1 || fread(&replica, 1, 1, fp) != 1)
		return false;

	ReplicaMode_Set(replica != 0);
	return true;
}

bool
ReplicaMode_Save(FILE *fp)
{
	const uint8 replica = g_replicaMode ? 1 : 0;

	return fwrite(&replica, 1, 1, fp) == 1;
}
