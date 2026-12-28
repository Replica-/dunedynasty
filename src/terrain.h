/** @file src/terrain.h Ground without repeating tiles: dunes, rock, mountains and concrete. */

#ifndef TERRAIN_H
#define TERRAIN_H

#include <stdbool.h>
#include "types.h"

extern bool g_detailed_terrain;     /* [graphics] detailed_terrain (default on). */

/* The original tiles, when the graphics are loaded. */
extern void Terrain_SetIcon(uint16 iconID, const unsigned char *rgb);
extern void Terrain_ReadIcons(void);
extern void Terrain_Uninit(void);

/* Once a frame, before any tiles are drawn. */
extern void Terrain_Begin(void);
extern void Terrain_SetTile(int packed, uint16 iconID);
extern void Terrain_End(void);

extern bool Terrain_Draws(uint16 iconID);
extern void Terrain_DrawTile(int tilex, int tiley, int x, int y);

#endif /* TERRAIN_H */
