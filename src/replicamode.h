/** @file src/replicamode.h Original or Replica: which rules a game is played by. */

#ifndef REPLICAMODE_H
#define REPLICAMODE_H

#include <stdbool.h>
#include <stdio.h>
#include "types.h"

/* True for the rules of this fork, false for those of Dune II.  Only changes between games:
 * set by the menu before the house selection, or by loading a game.
 */
extern bool g_replicaMode;

extern void ReplicaMode_Set(bool replica);

/* Gives the units that differ the numbers of the mode.  To be called after the unit table is set up. */
extern void ReplicaMode_ApplyStats(void);

extern bool ReplicaMode_Load(FILE *fp, uint32 length);
extern bool ReplicaMode_Save(FILE *fp);

#endif
