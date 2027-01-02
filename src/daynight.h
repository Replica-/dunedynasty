/** @file src/daynight.h Day and night, with shadows and headlights. */

#ifndef DAYNIGHT_H
#define DAYNIGHT_H

#include <stdbool.h>
#include "house.h"

extern bool g_day_night;            /* Always on; no longer an option. */
extern float g_debugTimeOfDay;      /* From --time-of-day <0-1>: freezes the clock.  Negative: normal. */
extern bool g_debugTestDayNight;    /* From --test-daynight: a screenshot after a few seconds, then quit. */

/* One full day and night is this many seconds of game time. */
#define DAYNIGHT_CYCLE_SECONDS 1728   /* 28.8 minutes: 20 minutes, made 20% longer twice.  The spice tax keeps to it too. */

extern bool DayNight_Active(void);
extern float DayNight_Phase(void);              /* 0 to 1 through the cycle. */
extern float DayNight_Daylight(void);           /* 1 in full day, 0 in full night. */
extern const char *DayNight_Name(void);         /* "Dawn", "Day", "Dusk" or "Night". */
extern bool DayNight_IsNight(void);

/* While it is night and a sandstorm blows, units see no further than this many
 * tiles.  0 when there is no such limit.
 */
extern int DayNight_VisionLimit(void);

/* Replica mode: while the radar of a house is on, the lights of its units reach further. */
extern bool DayNight_RadarHelpsLights(enum HouseType houseID);

/* How far units and buildings see compared with the usual: a third further in daylight, shrinking
 * through dusk to well under what they usually see at night.  1 when there is no day and night.
 */
extern float DayNight_VisionScale(void);

extern void DayNight_Tick(void);                /* Server logic: night turns fog of war on. */
extern void DayNight_RestoreFog(void);          /* Gives back the player's own fog of war setting. */

/* A gun or rocket fired here just now: it lights up the ground around the muzzle. */
extern void DayNight_NoteMuzzleFlash(tile32 position, bool big);

/* How strong shadows are, 1 in full day.  They go as the sun does, and are gone before it is quite dark. */
extern float DayNight_ShadowStrength(void);

extern void DayNight_DrawShadows(void);         /* Viewport, after the tiles, before the units. */
extern void DayNight_DrawDarkness(void);        /* Viewport, over everything, with the lights. */
extern void DayNight_DrawClock(void);           /* A dial in the corner of the map, after the interface. */
extern int DayNight_ClockWidth(void);           /* In pixels, 0 when there is none. */

#endif /* DAYNIGHT_H */
