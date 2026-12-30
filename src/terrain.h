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

/* The whole map with its dunes pressed down, TERRAIN_PRESSED_DETAIL pixels to one
 * of the game, see-through where there is no sand.  NULL if there is none.
 */
#define TERRAIN_PRESSED_DETAIL 2
struct ALLEGRO_BITMAP;
extern struct ALLEGRO_BITMAP *Terrain_GetPressed(void);

/* The rock and mountains of the whole map in one colour, with their own edges.  The top left
 * of the map is at x,y, and a pixel is one of the game.  False if there is no such picture.
 */
extern bool Terrain_DrawRockMask(int x, int y, unsigned char r, unsigned char g, unsigned char b, unsigned char alpha);

#endif /* TERRAIN_H */
