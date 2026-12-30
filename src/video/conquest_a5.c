/* conquest_a5.c
 *
 * The repainted conquest map ("Select your next conquest") and title screen.
 *
 * Every region of the map is a picture of its own, in shades of grey, which is
 * tinted with the colour of the house that owns it:
 *
 *   gfx/hires/conquest/frame0.jpg ... frame2.jpg   the screen, for each emblem
 *   gfx/hires/conquest/side.jpg                    the wall beside it in a wide window
 *   gfx/hires/conquest/titles.png                  the title in three languages, and its edge
 *   gfx/hires/conquest/planet.jpg, terrain.jpg     the 304x120 view, without the regions
 *   gfx/hires/conquest/borders.png                 the borders between the regions
 *   gfx/hires/conquest/region1.png ... region27.png
 *   gfx/hires/conquest/arrows.png                  8 arrows, and 4 frames of their gleam
 *   gfx/hires/title/back.jpg, logo.png             the title screen
 */

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <allegro5/allegro.h>
#include <allegro5/allegro_primitives.h>
#include "../os/math.h"
#include "../os/common.h"

#include "conquest_a5.h"
#include "titlestars.h"

#include "../file.h"
#include "../gfx.h"
#include "../newui/strategicmap.h"
#include "../shape.h"
#include "video.h"

extern ALLEGRO_COLOR paltoRGB[256];

/* The view in the frame. */
#define VIEW_X 8
#define VIEW_Y 24
#define VIEW_W 304
#define VIEW_H 120

/* How much longer than the original the frame can get, by repeating its middle. */
#define FRAME_EXTRA_MAX 240
#define FRAME_MIDDLE 160
#define FRAME_END 64

/* How much wider than the original the screen is now. */
static float s_extra = 0.0f;

/* The region pictures go on for this much around the original pieces. */
#define REGION_MARGIN 2

static struct {
	bool loaded;
	bool available;

	ALLEGRO_BITMAP *frame[3];
	ALLEGRO_BITMAP *side;
	ALLEGRO_BITMAP *titles;
	ALLEGRO_BITMAP *layer[CONQUEST_LAYER_MAX];
	ALLEGRO_BITMAP *region[1 + STRATEGIC_MAP_MAX_REGIONS];
	ALLEGRO_BITMAP *arrows;
} s_conquest;

static struct {
	bool loaded;
	ALLEGRO_BITMAP *back;
	ALLEGRO_BITMAP *stars;
	ALLEGRO_BITMAP *logo;
	ALLEGRO_BITMAP *subtitle;
} s_title;

static struct {
	bool loaded;
	ALLEGRO_BITMAP *picture[2];     /* Original and Replica. */
} s_mode;

static struct {
	bool loaded;
	ALLEGRO_BITMAP *logo;
	ALLEGRO_BITMAP *star;
} s_westwood;

static ALLEGRO_BITMAP *
ConquestA5_Load(const char *name)
{
	char path[PATH_MAX];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(path, sizeof(path), "%s/gfx/hires/%s", g_dune_data_dir, name);
#pragma GCC diagnostic pop

	if (!al_filename_exists(path))
		return NULL;

	const int flags = al_get_new_bitmap_flags();
	al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
	ALLEGRO_BITMAP *bmp = al_load_bitmap(path);
	al_set_new_bitmap_flags(flags);

	return bmp;
}

static void
ConquestA5_DrawScaled(ALLEGRO_BITMAP *bmp, ALLEGRO_COLOR tint, float x, float y, float w, float h)
{
	al_draw_tinted_scaled_bitmap(bmp, tint, 0, 0, al_get_bitmap_width(bmp), al_get_bitmap_height(bmp), x, y, w, h, 0);
}

/* The colour of a house in the current palette, which the player may have changed. */
static ALLEGRO_COLOR
ConquestA5_HouseColour(enum HouseType houseID, float brightness, float white)
{
	const ALLEGRO_COLOR c = paltoRGB[CONQUEST_COLOUR + 16 * houseID];

	return al_map_rgb_f(
			min(1.0f, c.r * brightness * (1.0f - white) + white),
			min(1.0f, c.g * brightness * (1.0f - white) + white),
			min(1.0f, c.b * brightness * (1.0f - white) + white));
}

bool
ConquestA5_Available(void)
{
	if (s_conquest.loaded)
		return s_conquest.available;

	bool ok = true;
	char name[64];

	s_conquest.loaded = true;

	for (int i = 0; i < 3; i++) {
		snprintf(name, sizeof(name), "conquest/frame%d.jpg", i);
		ok = ((s_conquest.frame[i] = ConquestA5_Load(name)) != NULL) && ok;
	}

	for (int i = 1; i <= STRATEGIC_MAP_MAX_REGIONS; i++) {
		snprintf(name, sizeof(name), "conquest/region%d.png", i);
		ok = ((s_conquest.region[i] = ConquestA5_Load(name)) != NULL) && ok;
	}

	ok = ((s_conquest.side = ConquestA5_Load("conquest/side.jpg")) != NULL) && ok;
	ok = ((s_conquest.titles = ConquestA5_Load("conquest/titles.png")) != NULL) && ok;
	ok = ((s_conquest.arrows = ConquestA5_Load("conquest/arrows.png")) != NULL) && ok;
	ok = ((s_conquest.layer[CONQUEST_LAYER_PLANET] = ConquestA5_Load("conquest/planet.jpg")) != NULL) && ok;
	ok = ((s_conquest.layer[CONQUEST_LAYER_TERRAIN] = ConquestA5_Load("conquest/terrain.jpg")) != NULL) && ok;
	ok = ((s_conquest.layer[CONQUEST_LAYER_BORDERS] = ConquestA5_Load("conquest/borders.png")) != NULL) && ok;

	s_conquest.available = ok;
	return ok;
}

/* The wall around the screen, where the window is not 4:3.  Every other piece is
 * mirrored, so that the joins do not show.
 */
static void
ConquestA5_DrawSides(void)
{
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_MENU];
	ALLEGRO_BITMAP *target = al_get_target_bitmap();
	const float left = div->x / div->scalex - s_extra / 2.0f;
	const float top = div->y / div->scaley;
	const float bottom = al_get_bitmap_height(target) / div->scaley - top;
	const float bw = al_get_bitmap_width(s_conquest.side);
	const float bh = al_get_bitmap_height(s_conquest.side);
	const float h = SCREEN_HEIGHT;
	const float w = 1.2f * h * bw / bh;
	const float edge = s_extra / 2.0f;
	const ALLEGRO_COLOR tint = al_map_rgb(150, 150, 150);     /* In the shade of the frame. */

	if (left < 0.5f && top < 0.5f)
		return;

	for (int j = (int)floorf(-top / h); j * h < bottom; j++) {
		for (int i = (int)ceilf(left / w); i > 0; i--) {
			const int flip = ((j & 1) ? ALLEGRO_FLIP_VERTICAL : 0);

			al_draw_tinted_scaled_bitmap(s_conquest.side, tint, 0, 0, bw, bh, -edge - i * w, j * h, w, h,
					flip | ((i & 1) ? ALLEGRO_FLIP_HORIZONTAL : 0));
			al_draw_tinted_scaled_bitmap(s_conquest.side, tint, 0, 0, bw, bh, SCREEN_WIDTH + edge + (i - 1) * w, j * h, w, h,
					flip | ((i & 1) ? 0 : ALLEGRO_FLIP_HORIZONTAL));
		}

		/* Above and below. */
		for (float x = -edge; j != 0 && x < SCREEN_WIDTH + edge; x += w)
			al_draw_tinted_scaled_bitmap(s_conquest.side, tint, 0, 0, bw, bh, x, j * h, w, h, 0);
	}

	/* The frame stands out from it. */
	for (int i = 0; left >= 0.5f && i < 10; i++) {
		const ALLEGRO_COLOR shadow = al_map_rgba_f(0.0f, 0.0f, 0.0f, 0.10f);

		al_draw_filled_rectangle(-edge - 1.0f - i, -top, -edge, bottom, shadow);
		al_draw_filled_rectangle(SCREEN_WIDTH + edge, -top, SCREEN_WIDTH + edge + 1.0f + i, bottom, shadow);
	}
}

float
ConquestA5_MapX(float x)
{
	return VIEW_X - s_extra / 2.0f + (x - VIEW_X) * (VIEW_W + s_extra) / VIEW_W;
}

float
ConquestA5_OriginalX(float x)
{
	return VIEW_X + (x - VIEW_X + s_extra / 2.0f) * VIEW_W / (VIEW_W + s_extra);
}

/* The left edge of the frame, 0 in the original. */
float
ConquestA5_GetLeft(void)
{
	return -s_extra / 2.0f;
}

/* The frame, made longer in the middle by going back and forth over the part next to it. */
static void
ConquestA5_DrawLongFrame(ALLEGRO_BITMAP *bmp)
{
	const ALLEGRO_COLOR white = al_map_rgb(255, 255, 255);
	const float zoom = al_get_bitmap_width(bmp) / (float)SCREEN_WIDTH;
	const float bh = al_get_bitmap_height(bmp);
	const float left = -s_extra / 2.0f;

	al_draw_tinted_scaled_bitmap(bmp, white, 0, 0, FRAME_MIDDLE * zoom, bh, left, 0, FRAME_MIDDLE, SCREEN_HEIGHT, 0);
	al_draw_tinted_scaled_bitmap(bmp, white, FRAME_MIDDLE * zoom, 0, (SCREEN_WIDTH - FRAME_MIDDLE) * zoom, bh,
			left + FRAME_MIDDLE + s_extra, 0, SCREEN_WIDTH - FRAME_MIDDLE, SCREEN_HEIGHT, 0);

	if (s_extra <= 0.0f)
		return;

	int folds = 2;
	while (s_extra / folds > FRAME_MIDDLE - FRAME_END)
		folds += 2;

	const float w = s_extra / folds;

	for (int i = 0; i < folds; i++) {
		al_draw_tinted_scaled_bitmap(bmp, white, (FRAME_MIDDLE - w) * zoom, 0, w * zoom, bh,
				left + FRAME_MIDDLE + i * w, 0, w, SCREEN_HEIGHT, (i & 1) ? 0 : ALLEGRO_FLIP_HORIZONTAL);
	}
}

/* title: 0 for English, 1 for French, 2 for German. */
bool
ConquestA5_DrawFrame(unsigned int emblem, enum HouseType houseID, int title)
{
	s_extra = 0.0f;

	if (emblem >= 3 || !ConquestA5_Available())
		return false;

	const ScreenDiv *div = &g_screenDiv[SCREENDIV_MENU];

	s_extra = clamp(0.0f, 2.0f * div->x / div->scalex, FRAME_EXTRA_MAX);

	const ALLEGRO_COLOR white = al_map_rgb(255, 255, 255);

	ConquestA5_DrawSides();

	ConquestA5_DrawLongFrame(s_conquest.frame[emblem]);

	/* The letters are in the upper half, and what goes below them (edge and shadow) in the lower. */
	const float w = al_get_bitmap_width(s_conquest.titles);
	const float h = al_get_bitmap_height(s_conquest.titles) / 6.0f;

	al_draw_tinted_scaled_bitmap(s_conquest.titles, white, 0, (3 + title) * h, w, h, VIEW_X, 0, VIEW_W, 24, 0);
	al_draw_tinted_scaled_bitmap(s_conquest.titles, ConquestA5_HouseColour(houseID, 1.0f, 0.0f),
			0, title * h, w, h, VIEW_X, 0, VIEW_W, 24, 0);
	return true;
}

bool
ConquestA5_DrawLayer(enum ConquestLayer layer)
{
	if (!ConquestA5_Available())
		return false;

	ALLEGRO_BITMAP *bmp = s_conquest.layer[layer];
	const float x = ConquestA5_MapX(VIEW_X);
	const float w = VIEW_W + s_extra;

	if (layer == CONQUEST_LAYER_PLANET) {
		/* Keep the planet round: what does not fit is cut off on the left, or above and below. */
		const float bw = al_get_bitmap_width(bmp);
		const float bh = al_get_bitmap_height(bmp);
		const float zoom = max(w / bw, 1.2f * VIEW_H / bh);
		const float sw = w / zoom;
		const float sh = 1.2f * VIEW_H / zoom;

		al_draw_scaled_bitmap(bmp, bw - sw, (bh - sh) / 2, sw, sh, x, VIEW_Y, w, VIEW_H, 0);
	} else {
		ConquestA5_DrawScaled(bmp, al_map_rgb(255, 255, 255), x, VIEW_Y, w, VIEW_H);
	}
	return true;
}

bool
ConquestA5_DrawRegion(enum HouseType houseID, int region, int x, int y)
{
	if (region < 1 || region > STRATEGIC_MAP_MAX_REGIONS || !ConquestA5_Available())
		return false;

	const float x1 = ConquestA5_MapX(x - REGION_MARGIN);
	const float w = ConquestA5_MapX(x + Shape_Width(SHAPE_MAP_PIECE + region) + REGION_MARGIN) - x1;
	const float h = Shape_Height(SHAPE_MAP_PIECE + region) + 2 * REGION_MARGIN;

	/* On the right is the sand of the region, and on the left the same in grey, for the house's
	 * colour.  Some of the sand shows through.  Level ground is not white in the grey one, to
	 * leave room for the light on the slopes.
	 */
	ALLEGRO_BITMAP *bmp = s_conquest.region[region];
	const float bw = al_get_bitmap_width(bmp) / 2.0f;
	const float bh = al_get_bitmap_height(bmp);
	const float solid = 0.94f;
	ALLEGRO_COLOR c = ConquestA5_HouseColour(houseID, 1.39f, 0.0f);

	c = al_map_rgba_f(c.r * solid, c.g * solid, c.b * solid, solid);

	al_draw_scaled_bitmap(bmp, bw, 0, bw, bh, x1, y - REGION_MARGIN, w, h, 0);
	al_draw_tinted_scaled_bitmap(bmp, c, 0, 0, bw, bh, x1, y - REGION_MARGIN, w, h, 0);
	return true;
}

/* arrow: 1 to 8. */
bool
ConquestA5_DrawArrow(enum HouseType houseID, int arrow, int x, int y, int frame)
{
	if (arrow < 1 || arrow > 8 || !ConquestA5_Available())
		return false;

	const float w = al_get_bitmap_width(s_conquest.arrows) / 8.0f;
	const float h = al_get_bitmap_height(s_conquest.arrows) / 5.0f;
	const float sx = (arrow - 1) * w;
	const float dx = ConquestA5_MapX(x + 8.0f) - 10.0f;     /* The middle of it moves, the size stays. */

	al_draw_tinted_scaled_bitmap(s_conquest.arrows, ConquestA5_HouseColour(houseID, 1.5f, 0.12f),
			sx, 0, w, h, dx, y - 2, 20, 20, 0);
	al_draw_scaled_bitmap(s_conquest.arrows, sx, (1 + (frame & 0x3)) * h, w, h, dx, y - 2, 20, 20, 0);
	return true;
}

/*--------------------------------------------------------------*/

/* Where the title picture goes: it covers the whole window, also beyond the
 * 4:3 of the menu, and what does not fit is cut off evenly.
 */
static void
ConquestA5_GetTitleArea(float *x, float *y, float *w, float *h)
{
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_MENU];
	ALLEGRO_BITMAP *target = al_get_target_bitmap();
	const float tw = al_get_bitmap_width(target);
	const float th = al_get_bitmap_height(target);
	const float bw = al_get_bitmap_width(s_title.back);
	const float bh = al_get_bitmap_height(s_title.back);
	const float zoom = max(tw / bw, th / bh);

	*w = bw * zoom / div->scalex;
	*h = bh * zoom / div->scaley;
	*x = ((tw - bw * zoom) / 2 - div->x) / div->scalex;
	*y = ((th - bh * zoom) / 2 - div->y) / div->scaley;
}

static void
ConquestA5_LoadTitle(void)
{
	if (!s_title.loaded) {
		s_title.loaded = true;
		s_title.back = ConquestA5_Load("title/back.jpg");
		s_title.stars = ConquestA5_Load("title/stars.png");
		s_title.logo = ConquestA5_Load("title/logo.png");
		s_title.subtitle = ConquestA5_Load("title/subtitle.png");
	}
}

/* The stars, over the background at x, y, w, h: each gets a little brighter and
 * darker at its own pace.  Only those between top and bottom.
 */
static void
ConquestA5_DrawStars(float x, float y, float w, float h, float top, float bottom, float brightness)
{
	if (s_title.stars == NULL)
		return;

	const float margin = 6.0f;
	const float zoomX = w / al_get_bitmap_width(s_title.back);
	const float zoomY = h / al_get_bitmap_height(s_title.back);
	const double now = al_get_time();
	int op, src, dst;

	al_get_blender(&op, &src, &dst);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ONE);
	al_hold_bitmap_drawing(true);

	for (int i = 0; i < (int)lengthof(s_titleStar); i++) {
		const float sx = s_titleStar[i].x + 0.5f, sy = s_titleStar[i].y + 0.5f;
		const float dy = y + sy * zoomY;

		if (dy < top || dy >= bottom)
			continue;

		/* Two waves that do not go together, so that it does not look regular. */
		const float phase = (i * 73 % 101) / 101.0f * 2.0f * ALLEGRO_PI;
		const double pace = 0.9 + (i * 37 % 53) / 53.0 * 1.5;
		const float wave = 0.6f * (float)sin(now * pace + phase) + 0.4f * (float)sin(now * pace * 2.3 + 2.0f * phase);

		/* As bright as painted on average.  A tint can't go over 1, so what is more is drawn on top. */
		for (float light = 1.0f + 0.6f * wave; light > 0.0f; light -= 1.0f) {
			const float c = brightness * min(1.0f, light);

			al_draw_tinted_scaled_bitmap(s_title.stars, al_map_rgb_f(c, c, c),
					sx - margin, sy - margin, 2 * margin, 2 * margin,
					x + (sx - margin) * zoomX, dy - margin * zoomY, 2 * margin * zoomX, 2 * margin * zoomY, 0);
		}
	}

	al_hold_bitmap_drawing(false);
	al_set_blender(op, src, dst);
}

bool
ConquestA5_DrawTitle(void)
{
	ConquestA5_LoadTitle();

	if (s_title.back == NULL || s_title.logo == NULL)
		return false;

	float x, y, w, h;
	ConquestA5_GetTitleArea(&x, &y, &w, &h);
	ConquestA5_DrawScaled(s_title.back, al_map_rgb(255, 255, 255), x, y, w, h);
	ConquestA5_DrawStars(x, y, w, h, y, y + h, 1.0f);

	/* The top and the bottom of the window fade towards black. */
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_MENU];
	const float edge = div->y / div->scaley;
	const float fade = 44.0f;
	const int strips = 88;

	for (int i = 0; i < strips; i++) {
		const float f = 1.0f - (i + 0.5f) / strips;
		const float alpha = 0.65f * f * f * (3.0f - 2.0f * f);
		const ALLEGRO_COLOR c = al_map_rgba_f(0.0f, 0.0f, 0.0f, alpha);
		const float y1 = i * fade / strips - edge;
		const float y2 = (i + 1) * fade / strips - edge;

		al_draw_filled_rectangle(x, y1, x + w, y2, c);
		al_draw_filled_rectangle(x, SCREEN_HEIGHT - y2, x + w, SCREEN_HEIGHT - y1, c);
	}

	/* As wide as the original letters, at the same place. */
	const float logoW = 224.0f;
	const float logoH = logoW * al_get_bitmap_height(s_title.logo) / al_get_bitmap_width(s_title.logo) / 1.2f;

	ConquestA5_DrawScaled(s_title.logo, al_map_rgb(255, 255, 255), (SCREEN_WIDTH - logoW) / 2.0f + 1.0f, 22.0f, logoW, logoH);

	/* The thin red line below it, fading out at both ends. */
	for (int i = 0; i < 40; i++) {
		const float f = min(1.0f, (i + 1) / 24.0f);
		const float w1 = 160.0f / 40;
		const float lineY = 72.5f;

		for (int side = 0; side < 2; side++) {
			const float x1 = (side == 0) ? i * w1 : SCREEN_WIDTH - (i + 1) * w1;

			al_draw_filled_rectangle(x1, lineY + 0.5f, x1 + w1, lineY + 1.7f, al_map_rgba_f(0.0f, 0.0f, 0.0f, 0.6f * f));
			al_draw_filled_rectangle(x1, lineY, x1 + w1, lineY + 1.0f, al_map_rgba_f(0.70f * f, 0.05f * f, 0.03f * f, f));
		}
	}

	return true;
}

/* "The Building of a Dynasty", which has smooth letters like the title. */
bool
ConquestA5_DrawSubtitle(void)
{
	if (s_title.back == NULL || s_title.subtitle == NULL)
		return false;

	ConquestA5_DrawScaled(s_title.subtitle, al_map_rgb(255, 255, 255), 0.0f, 80.0f, SCREEN_WIDTH, 24.0f);
	return true;
}

/* Draw a strip of the background again, over something that fades out or in. */
void
ConquestA5_DrawTitleStrip(float y1, float y2, float alpha)
{
	if (s_title.back == NULL)
		return;

	float x, y, w, h;
	ConquestA5_GetTitleArea(&x, &y, &w, &h);

	const float zoom = al_get_bitmap_height(s_title.back) / h;

	al_draw_tinted_scaled_bitmap(s_title.back, al_map_rgba_f(alpha, alpha, alpha, alpha),
			0, (y1 - y) * zoom, al_get_bitmap_width(s_title.back), (y2 - y1) * zoom, x, y1, w, y2 - y1, 0);
	ConquestA5_DrawStars(x, y, w, h, y1, y2, alpha);
}

/* The dunes of the title screen, darkened. */
bool
ConquestA5_DrawModeBack(void)
{
	ConquestA5_LoadTitle();

	if (s_title.back == NULL)
		return false;

	float x, y, w, h;
	ConquestA5_GetTitleArea(&x, &y, &w, &h);
	ConquestA5_DrawScaled(s_title.back, al_map_rgb(110, 110, 110), x, y, w, h);
	ConquestA5_DrawStars(x, y, w, h, y, y + h, 110 / 255.0f);
	return true;
}

static void
ConquestA5_LoadMode(void)
{
	if (!s_mode.loaded) {
		s_mode.loaded = true;
		s_mode.picture[0] = ConquestA5_Load("title/mode_original.jpg");
		s_mode.picture[1] = ConquestA5_Load("title/mode_replica.jpg");
	}
}

void
ConquestA5_DrawModePicture(bool replica, float x, float y, float w, float h, float brightness)
{
	ConquestA5_LoadMode();

	if (s_mode.picture[replica ? 1 : 0] != NULL)
		ConquestA5_DrawScaled(s_mode.picture[replica ? 1 : 0], al_map_rgb_f(brightness, brightness, brightness), x, y, w, h);
}

/* The Westwood Studios logo of the introduction, with stars that twinkle at the same places and
 * moments as in WESTWOOD.WSA.  frame: of that film, may be in between two.
 */
bool
ConquestA5_DrawWestwood(float frame, float alpha)
{
	static const struct {
		float frame, x, y;
	} star[3] = {
		{ 4.0f, 77.5f, 53.5f }, { 8.0f, 256.5f, 66.5f }, { 12.0f, 165.5f, 93.5f }
	};

	if (!s_westwood.loaded) {
		s_westwood.loaded = true;
		s_westwood.logo = ConquestA5_Load("title/westwood.png");
		s_westwood.star = ConquestA5_Load("title/star.png");
	}

	if (s_westwood.logo == NULL || s_westwood.star == NULL)
		return false;

	const ALLEGRO_COLOR c = al_map_rgba_f(alpha, alpha, alpha, alpha);

	/* The picture has the part of the film from line 50 down to line 112. */
	ConquestA5_DrawScaled(s_westwood.logo, c, 0.0f, 50.0f, SCREEN_WIDTH, 446.0f / 7.2f);

	for (int i = 0; i < 3; i++) {
		const float f = 1.0f - fabsf(frame - star[i].frame) / 2.6f;
		const float size = 9.0f * f * f;

		if (f > 0.0f)
			ConquestA5_DrawScaled(s_westwood.star, c, star[i].x - size, star[i].y - size / 1.2f, 2.0f * size, 2.0f * size / 1.2f);
	}

	return true;
}

void
ConquestA5_Uninit(void)
{
	for (int i = 0; i < 3; i++)
		al_destroy_bitmap(s_conquest.frame[i]);

	for (int i = 0; i < CONQUEST_LAYER_MAX; i++)
		al_destroy_bitmap(s_conquest.layer[i]);

	for (int i = 1; i <= STRATEGIC_MAP_MAX_REGIONS; i++)
		al_destroy_bitmap(s_conquest.region[i]);

	al_destroy_bitmap(s_conquest.side);
	al_destroy_bitmap(s_conquest.titles);
	al_destroy_bitmap(s_conquest.arrows);
	al_destroy_bitmap(s_title.back);
	al_destroy_bitmap(s_title.stars);
	al_destroy_bitmap(s_title.logo);
	al_destroy_bitmap(s_title.subtitle);

	memset(&s_conquest, 0, sizeof(s_conquest));
	memset(&s_title, 0, sizeof(s_title));

	al_destroy_bitmap(s_mode.picture[0]);
	al_destroy_bitmap(s_mode.picture[1]);
	memset(&s_mode, 0, sizeof(s_mode));

	al_destroy_bitmap(s_westwood.logo);
	al_destroy_bitmap(s_westwood.star);
	memset(&s_westwood, 0, sizeof(s_westwood));
}
