#ifndef VIDEO_HDR_A5_H
#define VIDEO_HDR_A5_H

#include <allegro5/allegro.h>

enum HdrMode {
	HDR_OFF,
	HDR_NORMAL,
	HDR_BRIGHT,
	HDR_BRIGHTEST,
	HDR_MODE_MAX
};

extern int g_hdr_mode;          /* [graphics] hdr (enum HdrMode; only for displays in HDR mode). */

extern bool HdrA5_Available(void);
extern bool HdrA5_Flip(ALLEGRO_DISPLAY *display);
extern void HdrA5_Uninit(void);

#endif
