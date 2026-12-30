/* pillar_a5.c
 *
 * The repainted pillar and rope of the side bar, and the marble of the menu bar.
 *
 * gfx/hires/sidebar/pillar.png has the pieces twice, side by side: at the left
 * the gold; at the right the part in the colour of the house, where red is the
 * place in its colours, from black through its seven colours to white, and
 * green how much of it there is.
 *
 * gfx/hires/sidebar/marble.jpg is 320 by 17 of the menu bar, and repeats.
 */

#include <stdio.h>
#include <string.h>
#include <allegro5/allegro.h>
#include <allegro5/allegro_primitives.h>
#include "../os/common.h"
#include "../os/math.h"

#include "pillar_a5.h"

#include "../file.h"
#include "../gfx.h"
#include "video_a5.h"

enum {
	SHEET_W = 216,
	SHEET_H = 400,

	PILLAR_X = 1,
	PILLAR_W = 12,
	BALL_H   = 12,
	CAP_H    = 5,
	TWIST_H  = 13,

	ROPE_X   = 14,      /* The rope across the side bar. */
	ROPE_H   = 6,
	ROPE_CAP = 4,
	ROPE_TWIST = 11,

	TOP_BALL_Y = 0,     /* From the top of the side bar. */
	LOW_BALL_Y = 12,    /* From its bottom. */
	MID_BALL_Y = 76     /* From its bottom, without the header of the radar. */
};

typedef struct Piece {
	int x, y, w, h;
} Piece;

static const Piece s_ball       = {   8,   8, 96, 115 };
static const Piece s_capTop     = {   8, 139, 96,  48 };
static const Piece s_capBottom  = {   8, 203, 96,  48 };
static const Piece s_twist      = {   8, 267, 96, 125 };
static const Piece s_ropeTwist  = { 120,   8, 88,  58 };
static const Piece s_ropeLeft   = { 120,  82, 32,  58 };
static const Piece s_ropeRight  = { 168,  82, 32,  58 };

static bool s_loaded;
static ALLEGRO_BITMAP *s_sheet;     /* In memory. */

static bool s_marbleLoaded;
static ALLEGRO_BITMAP *s_marble;

static struct {
	ALLEGRO_BITMAP *bmp;
	unsigned char ramp[7][3];
} s_house[HOUSE_NEUTRAL];

static void
PillarA5_Load(void)
{
	char path[PATH_MAX];

	if (s_loaded)
		return;

	s_loaded = true;

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(path, sizeof(path), "%s/gfx/hires/sidebar/pillar.png", g_dune_data_dir);
#pragma GCC diagnostic pop

	if (!al_filename_exists(path))
		return;

	const int flags = al_get_new_bitmap_flags();
	al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
	s_sheet = al_load_bitmap(path);
	al_set_new_bitmap_flags(flags);

	if (s_sheet != NULL && (al_get_bitmap_width(s_sheet) != 2 * SHEET_W || al_get_bitmap_height(s_sheet) != SHEET_H)) {
		al_destroy_bitmap(s_sheet);
		s_sheet = NULL;
	}
}

/* The pieces in the colours of a house, which the player may have changed. */
static ALLEGRO_BITMAP *
PillarA5_GetHouse(enum HouseType houseID)
{
	unsigned char ramp[7][3];

	PillarA5_Load();
	if (s_sheet == NULL || houseID >= HOUSE_NEUTRAL)
		return NULL;

	VideoA5_GetHouseRamp(houseID, ramp);
	if (s_house[houseID].bmp != NULL && memcmp(ramp, s_house[houseID].ramp, sizeof(ramp)) == 0)
		return s_house[houseID].bmp;

	if (s_house[houseID].bmp == NULL) {
		const int flags = al_get_new_bitmap_flags();

		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
		s_house[houseID].bmp = al_create_bitmap(SHEET_W, SHEET_H);
		al_set_new_bitmap_flags(flags);

		if (s_house[houseID].bmp == NULL)
			return NULL;
	}

	/* Black, the seven colours from dark to bright, and white. */
	int colour[9][3] = { { 0, 0, 0 } };

	for (int i = 0; i < 7; i++) {
		for (int c = 0; c < 3; c++)
			colour[7 - i][c] = ramp[i][c];
	}

	for (int c = 0; c < 3; c++)
		colour[8][c] = 240;

	ALLEGRO_LOCKED_REGION *from = al_lock_bitmap(s_sheet, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);
	ALLEGRO_LOCKED_REGION *to = al_lock_bitmap(s_house[houseID].bmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

	for (int y = 0; from != NULL && to != NULL && y < SHEET_H; y++) {
		const unsigned char *gold = (const unsigned char *)from->data + from->pitch * y;
		const unsigned char *house = gold + 4 * SHEET_W;
		unsigned char *out = (unsigned char *)to->data + to->pitch * y;

		for (int x = 0; x < SHEET_W; x++, gold += 4, house += 4, out += 4) {
			const int place = 8 * house[0];
			const int i = min(place / 255, 7);
			const int part = place - 255 * i;

			for (int c = 0; c < 3; c++) {
				const int v = (colour[i][c] * (255 - part) + colour[i + 1][c] * part) / 255;

				out[c] = min(255, gold[c] + v * house[1] / 255);
			}

			out[3] = 255;
		}
	}

	if (from != NULL)
		al_unlock_bitmap(s_sheet);

	if (to != NULL)
		al_unlock_bitmap(s_house[houseID].bmp);

	memcpy(s_house[houseID].ramp, ramp, sizeof(ramp));
	return s_house[houseID].bmp;
}

/* A piece, or the part of it at the left or top, w by h large. */
static void
PillarA5_DrawPiece(ALLEGRO_BITMAP *bmp, const Piece *p, float partw, float parth, float x, float y, float w, float h, float left, float scale)
{
	al_draw_scaled_bitmap(bmp, p->x, p->y, p->w * partw, p->h * parth, left + scale * x, scale * y, scale * w, scale * h, 0);
}

static void
PillarA5_DrawPillar(ALLEGRO_BITMAP *bmp, int y1, int y2, float left, float scale)
{
	/* The twists start below the upper cap and end under the lower one. */
	for (int y = y1 + CAP_H; y < y2 - CAP_H; y += TWIST_H) {
		const int h = min(TWIST_H, y2 - CAP_H - y);

		PillarA5_DrawPiece(bmp, &s_twist, 1.0f, (float)h / TWIST_H, PILLAR_X, y, PILLAR_W, h, left, scale);
	}

	PillarA5_DrawPiece(bmp, &s_capTop, 1.0f, 1.0f, PILLAR_X, y1, PILLAR_W, CAP_H, left, scale);
	PillarA5_DrawPiece(bmp, &s_capBottom, 1.0f, 1.0f, PILLAR_X, y2 - CAP_H, PILLAR_W, CAP_H, left, scale);
}

void
PillarA5_Draw(enum HouseType houseID, int height, float x, float scale)
{
	ALLEGRO_BITMAP *bmp = PillarA5_GetHouse(houseID);
	const int mid = height - GFX_RadarHeaderHeight() - MID_BALL_Y;
	const int low = height - LOW_BALL_Y;
	const ALLEGRO_COLOR black = al_map_rgb(0, 0, 0);

	if (bmp == NULL || mid < TOP_BALL_Y + BALL_H + 2 * CAP_H + 1)
		return;

	al_draw_filled_rectangle(x, scale * TOP_BALL_Y, x + scale * (PILLAR_X + PILLAR_W + 1), scale * height, black);

	PillarA5_DrawPiece(bmp, &s_ball, 1.0f, 1.0f, PILLAR_X, TOP_BALL_Y, PILLAR_W, BALL_H, x, scale);
	PillarA5_DrawPillar(bmp, TOP_BALL_Y + BALL_H, mid - 1, x, scale);
	PillarA5_DrawPiece(bmp, &s_ball, 1.0f, 1.0f, PILLAR_X, mid, PILLAR_W, BALL_H, x, scale);
	PillarA5_DrawPillar(bmp, mid + BALL_H, low - 1, x, scale);
	PillarA5_DrawPiece(bmp, &s_ball, 1.0f, 1.0f, PILLAR_X, low, PILLAR_W, BALL_H, x, scale);

	/* The rope from the middle ball to the edge of the screen. */
	const int y = mid + 3;
	const int x2 = SIDEBAR_WIDTH - ROPE_CAP;

	al_draw_filled_rectangle(x + scale * ROPE_X, scale * (y - 1), x + scale * SIDEBAR_WIDTH, scale * (y + ROPE_H + 1), black);

	for (int rx = ROPE_X + ROPE_CAP; rx < x2; rx += ROPE_TWIST) {
		const int w = min(ROPE_TWIST, x2 - rx);

		PillarA5_DrawPiece(bmp, &s_ropeTwist, (float)w / ROPE_TWIST, 1.0f, rx, y, w, ROPE_H, x, scale);
	}

	PillarA5_DrawPiece(bmp, &s_ropeLeft, 1.0f, 1.0f, ROPE_X, y, ROPE_CAP, ROPE_H, x, scale);
	PillarA5_DrawPiece(bmp, &s_ropeRight, 1.0f, 1.0f, x2, y, ROPE_CAP, ROPE_H, x, scale);
}

/* False if there is no repainted marble. */
bool
PillarA5_DrawMarble(float x, float y)
{
	if (!s_marbleLoaded) {
		char path[PATH_MAX];

		s_marbleLoaded = true;

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
		snprintf(path, sizeof(path), "%s/gfx/hires/sidebar/marble.jpg", g_dune_data_dir);
#pragma GCC diagnostic pop

		if (al_filename_exists(path)) {
			const int flags = al_get_new_bitmap_flags();

			al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
			s_marble = al_load_bitmap(path);
			al_set_new_bitmap_flags(flags);
		}
	}

	if (s_marble == NULL)
		return false;

	al_draw_scaled_bitmap(s_marble, 0, 0, al_get_bitmap_width(s_marble), al_get_bitmap_height(s_marble), x, y, 320, 17, 0);
	return true;
}

void
PillarA5_Uninit(void)
{
	al_destroy_bitmap(s_marble);
	s_marble = NULL;
	s_marbleLoaded = false;

	al_destroy_bitmap(s_sheet);
	s_sheet = NULL;
	s_loaded = false;

	for (enum HouseType h = HOUSE_HARKONNEN; h < HOUSE_NEUTRAL; h++)
		al_destroy_bitmap(s_house[h].bmp);

	memset(s_house, 0, sizeof(s_house));
}
