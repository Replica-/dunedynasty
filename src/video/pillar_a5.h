/* pillar_a5.h: the repainted pillar and rope of the side bar (gfx/hires/sidebar). */

#ifndef VIDEO_PILLAR_A5_H
#define VIDEO_PILLAR_A5_H

#include "../house.h"

/* Drawn over the original side bar, which is height high and starts at x, all
 * in its own pixels, scale times as large.  Does nothing without the picture.
 */
extern void PillarA5_Draw(enum HouseType houseID, int height, float x, float scale);
extern bool PillarA5_DrawMarble(float x, float y);
extern void PillarA5_Uninit(void);

#endif
