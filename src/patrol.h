/** @file src/patrol.h Replica: the player's Area Guard and Patrol orders for ground units. */

#ifndef PATROL_H
#define PATROL_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "types.h"
#include "enum_unit.h"

struct Unit;

/* The most orders a unit has: its own four, and these two. */
#define MAX_UNIT_ORDERS 6

extern bool g_debugTestPatrol;      /* From --test-patrol: logs to patrol_test.log, then quits. */

extern bool Patrol_HasExtraOrders(const struct Unit *u);    /* Fighting units on the ground, in Replica mode. */
extern int Patrol_GetOrders(const struct Unit *u, enum UnitActionType orders[MAX_UNIT_ORDERS]);    /* The buttons it gets, in order.  Returns how many. */
extern enum UnitActionType Patrol_SimilarOrder(const struct Unit *u, enum UnitActionType action);    /* What an order picked for another unit of the group means for this one, or ACTION_INVALID. */
extern uint16 Patrol_OrderSound(enum UnitActionType action);
extern enum UnitActionType Patrol_CurrentOrder(const struct Unit *u);    /* ACTION_PATROL, ACTION_AREA_GUARD, or ACTION_INVALID if it has another order. */

extern void Patrol_Clear(const struct Unit *u);             /* A new unit, or it was given another order. */
extern void Patrol_ClearAll(void);
extern void Patrol_StartAreaGuard(struct Unit *u);          /* Server: guard the area around where it is. */
extern void Patrol_Start(struct Unit *u, uint16 encoded);   /* Server: back and forth between where it is and there. */
extern void Patrol_Tick(void);                              /* Server logic. */
extern void Patrol_DebugTest(void);                         /* Server logic, with --test-patrol. */

extern bool Patrol_Load(FILE *fp, uint32 length);
extern bool Patrol_Save(FILE *fp);

#endif /* PATROL_H */
