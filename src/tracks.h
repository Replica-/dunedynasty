/** @file src/tracks.h The marks vehicles press into the sand. */

#ifndef TRACKS_H
#define TRACKS_H

#include <stdbool.h>
#include "types.h"

/* Follows the vehicles, and draws the marks: once a frame, in the viewport, on the bare ground. */
extern void Tracks_Draw(void);
extern void Tracks_Uninit(void);

/* Whether this is one of the original pictures of tracks, which these stand in for. */
extern bool Tracks_Replaces(uint16 iconID);

#endif /* TRACKS_H */
