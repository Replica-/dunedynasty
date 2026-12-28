/** @file src/relief.h Shadows that buildings cast on the ground, in their own shapes. */

#ifndef RELIEF_H
#define RELIEF_H

#include <stdbool.h>
#include "types.h"

/* The heights are worked out from the pictures in the player's own Dune II files.
 * The pixels are palette entries; pal has three bytes for each entry.
 */
extern void Relief_InitBegin(const unsigned char *pal);
extern void Relief_InitGround(const unsigned char *pixels, int stride, int w, int h);
extern void Relief_InitFlat(int iconID);         /* Plain ground, though buildings use it too. */
extern void Relief_InitBuilding(const uint16 *iconIDs, int tilesWide, int tilesHigh, const unsigned char *pixels, int stride);
extern void Relief_InitEnd(void);
extern void Relief_Uninit(void);

/* The shadow of a building at x, y; dx, dy is how far its highest part throws it.
 * False if nothing is known about these icons, or there are no shaders.
 */
extern bool Relief_DrawShadow(const uint16 *iconIDs, int tilesWide, int tilesHigh, int x, int y, float dx, float dy, float alpha);

#endif /* RELIEF_H */
