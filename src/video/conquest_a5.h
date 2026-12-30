/* conquest_a5.h: the repainted conquest map and title screen (gfx/hires/conquest, gfx/hires/title). */

#ifndef VIDEO_CONQUEST_A5_H
#define VIDEO_CONQUEST_A5_H

#include <stdbool.h>
#include "../house.h"

enum ConquestLayer {
	CONQUEST_LAYER_PLANET,
	CONQUEST_LAYER_TERRAIN,     /* The surface, without the borders. */
	CONQUEST_LAYER_BORDERS,

	CONQUEST_LAYER_MAX
};

/* All of these are drawn in the units of the original 320x200 screen, and
 * return false if there is no repainted picture, so that the original is used.
 */
extern bool ConquestA5_Available(void);
extern bool ConquestA5_DrawFrame(unsigned int emblem, enum HouseType houseID, int title);

/* In a wide window the frame is longer and the map wider than in the original:
 * where a place on the original screen is now, and the other way round.
 */
extern float ConquestA5_MapX(float x);
extern float ConquestA5_OriginalX(float x);
extern float ConquestA5_GetLeft(void);

extern bool ConquestA5_DrawLayer(enum ConquestLayer layer);
extern bool ConquestA5_DrawRegion(enum HouseType houseID, int region, int x, int y);
extern bool ConquestA5_DrawArrow(enum HouseType houseID, int arrow, int x, int y, int frame);

extern bool ConquestA5_DrawTitle(void);
extern bool ConquestA5_DrawSubtitle(void);
extern void ConquestA5_DrawTitleStrip(float y1, float y2, float alpha);

/* The screen to choose between Original and Replica. */
extern bool ConquestA5_DrawModeBack(void);
extern void ConquestA5_DrawModePicture(bool replica, float x, float y, float w, float h, float brightness);

extern bool ConquestA5_DrawWestwood(float frame, float alpha);

extern void ConquestA5_Uninit(void);

#endif
