/** @file src/terrain.c Ground without repeating tiles: dunes, spice, rock, mountains and concrete.
 *
 * The ground of the whole map is one picture in true colour, different on each map,
 * and finer than the tiles of the game.  Those only tell what the ground is made of;
 * how it looks is worked out here.  A tile is painted again when the game changes it.
 */

#ifdef __GNUC__
/* There are a million pixels to work out when a map starts, also in debug builds. */
#pragma GCC optimize ("O2")
#endif

#include <allegro5/allegro.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "terrain.h"

#include "file.h"
#include "map.h"
#include "os/common.h"
#include "scenario.h"
#include "sprites.h"
#include "tools/coord.h"
#include "timer/timer.h"

enum {
	TILE = 16,
	SIZE = MAP_SIZE_MAX * TILE,
	DETAIL = 4,                 /* Pixels of the picture to one of the game. */
	FINE = DETAIL * TILE,
	PICTURE_SIZE = DETAIL * SIZE,
	NUM_TILES = MAP_SIZE_MAX * MAP_SIZE_MAX,
	PRESSED_FINE = TERRAIN_PRESSED_DETAIL * TILE,
	PRESSED_SIZE = TERRAIN_PRESSED_DETAIL * SIZE,
	PRESSED_STEP = DETAIL / TERRAIN_PRESSED_DETAIL,
	MAX_THREADS = 8,
	TEXTURE_SIZE = 1024,
	NUM_LANDSCAPE = 83,         /* The landscape, and the two spice blooms after it. */
	NUM_ICONS = NUM_LANDSCAPE + 1,
	MAX_COLOURS = 32,
	NO_TILE = 0xFFFF
};

enum Ground { GROUND_KEEP, GROUND_SAND, GROUND_ROCK, GROUND_MOUNTAIN, GROUND_CONCRETE };

/* What there is of a kind of ground at each pixel of the game, with soft edges. */
enum Mask { MASK_ROCK, MASK_MOUNTAIN, MASK_SPICE, NUM_MASKS };

/* Pictures of the ground, in gfx/terrain. */
enum Texture { TEXTURE_GRAVEL, TEXTURE_ROCK, NUM_TEXTURES };

typedef struct Colour {
	float r, g, b;
} Colour;

typedef struct ColourSet {
	int num;
	unsigned char rgb[MAX_COLOURS][3];
} ColourSet;

bool g_detailed_terrain = true;

static ALLEGRO_BITMAP *s_picture;
static unsigned char *s_pixels;     /* The same as s_picture. */
static ALLEGRO_BITMAP *s_pressed;   /* The sand where vehicles went over the dunes. */
static unsigned char *s_pressedPixels;
static ALLEGRO_BITMAP *s_rock;      /* White, as solid as there is rock or mountain. */
static unsigned char *s_rockPixels;
static unsigned char *s_texture[NUM_TEXTURES];
static unsigned char *s_raw[NUM_MASKS];     /* Straight from the tiles. */
static unsigned char *s_mask[NUM_MASKS];    /* Softened. */
static float s_room[MAP_SIZE_MAX][MAP_SIZE_MAX];            /* How high the dunes may be. */
static uint32 s_seed;
static float s_windx, s_windy;

static uint16 s_tile[MAP_SIZE_MAX * MAP_SIZE_MAX];          /* What is painted there. */
static bool s_dirty[MAP_SIZE_MAX * MAP_SIZE_MAX];
static bool s_waiting[MAP_SIZE_MAX * MAP_SIZE_MAX];         /* Its masks are done, and it is still to be painted. */
static bool s_now[MAP_SIZE_MAX * MAP_SIZE_MAX];             /* Those to work on in this step. */
static bool s_yard[MAP_SIZE_MAX * MAP_SIZE_MAX];            /* A construction yard stands on the gravel. */
static uint16 s_yardIcon[MAP_SIZE_MAX * MAP_SIZE_MAX];
static bool s_flat[MAP_SIZE_MAX * MAP_SIZE_MAX];            /* There is or was something the sand lies flat round. */
static uint32 s_madeFor;
static bool s_made;

static unsigned char s_icon[NUM_ICONS][TILE * TILE][3];
static unsigned char s_ground[NUM_ICONS][TILE * TILE];      /* enum Ground. */

/*--------------------------------------------------------------*/

/* @return Where the icon is in s_icon, or -1 if it is not one of the ground. */
static int
Terrain_IconIndex(uint16 iconID)
{
	if (iconID == g_builtSlabSpriteID)
		return NUM_LANDSCAPE;

	return (g_landscapeSpriteID <= iconID && iconID < g_landscapeSpriteID + NUM_LANDSCAPE) ? iconID - g_landscapeSpriteID : -1;
}

/* The pictures of the construction yard have gravel between its buildings, not a floor. */
static bool
Terrain_IsYard(uint16 iconID)
{
	if (Terrain_IconIndex(iconID) >= 0)
		return false;

	for (int i = g_iconMap[ICM_ICONGROUP_CONSTRUCTION_YARD]; i < g_iconMap[ICM_ICONGROUP_CONSTRUCTION_YARD + 1]; i++) {
		if (g_iconMap[i] == iconID)
			return true;
	}

	return false;
}

bool
Terrain_Draws(uint16 iconID)
{
	return g_detailed_terrain && s_made && Terrain_IconIndex(iconID) >= 0;
}

/* The original icon, as red, green and blue for each pixel. */
void
Terrain_SetIcon(uint16 iconID, const unsigned char *rgb)
{
	const int i = Terrain_IconIndex(iconID);

	if (i >= 0)
		memcpy(s_icon[i], rgb, sizeof(s_icon[i]));
}

static void
Terrain_CollectColours(int icon, ColourSet *set)
{
	set->num = 0;

	for (int i = 0; i < TILE * TILE; i++) {
		int k;

		for (k = 0; k < set->num && memcmp(set->rgb[k], s_icon[icon][i], 3) != 0; k++) {}

		if (k == set->num && set->num < MAX_COLOURS)
			memcpy(set->rgb[set->num++], s_icon[icon][i], 3);
	}
}

static bool
Terrain_HasColour(const ColourSet *set, const unsigned char *rgb)
{
	for (int k = 0; k < set->num; k++) {
		if (memcmp(set->rgb[k], rgb, 3) == 0)
			return true;
	}

	return false;
}

/* Tell two kinds of ground in a tile apart by their colours.  Colours that both
 * have go with the pixels round them, and those of the edge are kept.
 */
static void
Terrain_Separate(int icon, const ColourSet *a, enum Ground ga, const ColourSet *b, enum Ground gb)
{
	int side[TILE * TILE];

	for (int i = 0; i < TILE * TILE; i++)
		side[i] = (Terrain_HasColour(b, s_icon[icon][i]) ? 1 : 0) - (Terrain_HasColour(a, s_icon[icon][i]) ? 1 : 0);

	for (int y = 0; y < TILE; y++) {
		for (int x = 0; x < TILE; x++) {
			const unsigned char *rgb = s_icon[icon][TILE * y + x];
			int sum = 0, num = 0;

			for (int dy = -2; dy <= 2; dy++) {
				for (int dx = -2; dx <= 2; dx++) {
					if (0 <= x + dx && x + dx < TILE && 0 <= y + dy && y + dy < TILE) {
						sum += side[TILE * (y + dy) + x + dx];
						num++;
					}
				}
			}

			const float s = (float)sum / num;
			const bool brown = (rgb[0] - rgb[2] > 45 && rgb[0] < 160 && !Terrain_HasColour(a, rgb));
			enum Ground g = GROUND_KEEP;

			if (brown && s < 0.6f && gb == GROUND_ROCK) {
				g = GROUND_KEEP;
			} else if (side[TILE * y + x] != 0) {
				g = (side[TILE * y + x] > 0) ? gb : ga;
			} else if (fabsf(s) > 0.2f) {
				g = (s > 0.0f) ? gb : ga;
			}

			s_ground[icon][TILE * y + x] = g;
		}
	}
}

/* Once all icons are set. */
void
Terrain_ReadIcons(void)
{
	ColourSet sand, rock, mountain;

	Terrain_CollectColours(0, &sand);
	Terrain_CollectColours(16, &rock);
	Terrain_CollectColours(48, &mountain);

	for (int icon = 0; icon < NUM_ICONS; icon++) {
		const enum LandscapeType type = (icon == NUM_LANDSCAPE)
			? LST_CONCRETE_SLAB : Map_GetLandscapeType_BySpriteID(g_landscapeSpriteID + icon, false);

		switch (type) {
			case LST_NORMAL_SAND:
			case LST_ENTIRELY_DUNE:
			case LST_PARTIAL_DUNE:
				memset(s_ground[icon], GROUND_SAND, sizeof(s_ground[icon]));
				break;

			case LST_PARTIAL_ROCK:
			case LST_MOSTLY_ROCK:
				Terrain_Separate(icon, &sand, GROUND_SAND, &rock, GROUND_ROCK);
				break;

			case LST_ENTIRELY_ROCK:
				memset(s_ground[icon], GROUND_ROCK, sizeof(s_ground[icon]));
				break;

			case LST_ENTIRELY_MOUNTAIN:
				memset(s_ground[icon], GROUND_MOUNTAIN, sizeof(s_ground[icon]));
				break;

			case LST_PARTIAL_MOUNTAIN:
				Terrain_Separate(icon, &rock, GROUND_ROCK, &mountain, GROUND_MOUNTAIN);
				break;

			case LST_CONCRETE_SLAB:
				memset(s_ground[icon], GROUND_CONCRETE, sizeof(s_ground[icon]));
				break;

			case LST_SPICE:
			case LST_THICK_SPICE:
			case LST_BLOOM_FIELD:
				for (int i = 0; i < TILE * TILE; i++) {
					const float dx = i % TILE - 7.5f, dy = i / TILE - 7.5f;
					const bool mound = (type == LST_BLOOM_FIELD && dx * dx + dy * dy < 7.4f * 7.4f);

					s_ground[icon][i] = (!mound && Terrain_HasColour(&sand, s_icon[icon][i])) ? GROUND_SAND : GROUND_KEEP;
				}
				break;

			default:
				memset(s_ground[icon], GROUND_KEEP, sizeof(s_ground[icon]));
				break;
		}
	}

	s_made = false;
}

/*--------------------------------------------------------------*/

static float
Terrain_Hash(int x, int y, uint32 salt)
{
	uint32 h = (uint32)x * 374761393u + (uint32)y * 668265263u + (s_seed + salt) * 2246822519u;

	h = (h ^ (h >> 13)) * 1274126177u;
	h ^= h >> 16;
	return (h & 0xFFFF) / 65535.0f;
}

/* Smooth noise, -1 to 1, that changes over about one unit. */
static float
Terrain_Noise(float x, float y, uint32 salt)
{
	const int ix = (int)floorf(x), iy = (int)floorf(y);
	float fx = x - ix, fy = y - iy;

	fx = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
	fy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);

	const float a = Terrain_Hash(ix, iy, salt), b = Terrain_Hash(ix + 1, iy, salt);
	const float c = Terrain_Hash(ix, iy + 1, salt), d = Terrain_Hash(ix + 1, iy + 1, salt);

	return 2.0f * ((a + (b - a) * fx) * (1.0f - fy) + (c + (d - c) * fx) * fy) - 1.0f;
}

static float
Terrain_Step(float a, float b, float v)
{
	v = fminf(fmaxf((v - a) / (b - a), 0.0f), 1.0f);
	return v * v * (3.0f - 2.0f * v);
}

/* A row of dunes: a long gentle rise into the wind, then a short steep drop. */
static float
Terrain_Row(float phase)
{
	const float p = phase - floorf(phase);
	const float crest = 0.74f;

	return (p < crest) ? powf(p / crest, 1.35f) : 1.0f - Terrain_Step(crest, 1.0f, p);
}

static Colour
Terrain_Mix(Colour a, Colour b, float t)
{
	const Colour c = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };

	return c;
}

static Colour
Terrain_Shade(Colour a, float f)
{
	const Colour c = { a.r * f, a.g * f, a.b * f };

	return c;
}

/* Several sizes of noise on top of each other, about -1 to 1. */
static float
Terrain_Fractal(float x, float y, int octaves, uint32 salt)
{
	float sum = 0.0f, high = 0.5f, all = 0.0f;

	for (int i = 0; i < octaves; i++) {
		sum += high * Terrain_Noise(x, y, salt + i);
		all += high;
		high *= 0.55f;

		/* Turn each a little, so that the grids do not show. */
		const float rx = 1.62f * x - 1.21f * y + 5.3f;

		y = 1.21f * x + 1.62f * y + 1.7f;
		x = rx;
	}

	return sum / all;
}

/* Sharp ridges with round hollows between them, 0 to 1. */
static float
Terrain_Ridges(float x, float y, int octaves, uint32 salt)
{
	float sum = 0.0f, high = 0.5f, all = 0.0f;

	for (int i = 0; i < octaves; i++) {
		const float n = 1.0f - fabsf(Terrain_Noise(x, y, salt + i));

		sum += high * n * n;
		all += high;
		high *= 0.5f;

		const float rx = 1.62f * x - 1.21f * y + 3.1f;

		y = 1.21f * x + 1.62f * y + 8.9f;
		x = rx;
	}

	return sum / all;
}

/* Turn a slope into light from the upper left, -1 to 1. */
static float
Terrain_Light(float dx, float dy)
{
	const float slope = 0.75f * dx + 0.66f * dy;

	return slope / sqrtf(1.0f + slope * slope);
}

static float
Terrain_Mask(enum Mask mask, float x, float y)
{
	x = fminf(fmaxf(x - 0.5f, 0.0f), SIZE - 1.001f);
	y = fminf(fmaxf(y - 0.5f, 0.0f), SIZE - 1.001f);

	const int ix = (int)x, iy = (int)y;
	const float fx = x - ix, fy = y - iy;
	const unsigned char *p = s_mask[mask] + SIZE * iy + ix;

	return ((p[0] * (1.0f - fx) + p[1] * fx) * (1.0f - fy) + (p[SIZE] * (1.0f - fx) + p[SIZE + 1] * fx) * fy) / 255.0f;
}

/* Between the values of four tiles. */
static float
Terrain_BetweenTiles(const float *v, int pitch, float tx, float ty)
{
	const int ix = (int)tx, iy = (int)ty;
	const float fx = Terrain_Step(0.0f, 1.0f, tx - ix), fy = Terrain_Step(0.0f, 1.0f, ty - iy);

	v += pitch * iy + ix;
	return (v[0] * (1.0f - fx) + v[1] * fx) * (1.0f - fy) + (v[pitch] * (1.0f - fx) + v[pitch + 1] * fx) * fy;
}

/* The dunes are higher where the map has dunes, and lie down towards rock. */
static void
Terrain_PlanDunes(void)
{
	for (int y = 0; y < MAP_SIZE_MAX; y++) {
		for (int x = 0; x < MAP_SIZE_MAX; x++) {
			switch (Map_GetLandscapeTypeOriginal(Tile_PackXY(x, y))) {
				case LST_ENTIRELY_DUNE: s_room[y][x] = 1.7f; break;
				case LST_PARTIAL_DUNE:  s_room[y][x] = 1.4f; break;
				case LST_NORMAL_SAND:
				case LST_BLOOM_FIELD:
				case LST_SPICE:
				case LST_THICK_SPICE:   s_room[y][x] = 0.9f; break;
				default:                s_room[y][x] = 0.0f; break;
			}
		}
	}

	/* The wind blows from the upper left, give or take, as the light falls from there. */
	const float wind = (0.12f + 0.2f * Terrain_Hash(1, 2, 3)) * ALLEGRO_PI;

	s_windx = cosf(wind);
	s_windy = sinf(wind);
}

static float
Terrain_DuneHeight(float x, float y)
{
	const float tx = fminf(fmaxf(x / TILE - 0.5f, 0.0f), MAP_SIZE_MAX - 1.001f);
	const float ty = fminf(fmaxf(y / TILE - 0.5f, 0.0f), MAP_SIZE_MAX - 1.001f);
	const float high = Terrain_BetweenTiles(s_room[0], MAP_SIZE_MAX, tx, ty);

	if (high <= 0.0f)
		return 0.0f;

	const float u = x * s_windx + y * s_windy;
	const float bend = Terrain_Noise(x / 88.0f, y / 88.0f, 11) + 0.45f * Terrain_Noise(x / 37.0f, y / 37.0f, 12);
	const float patch = Terrain_Step(-0.55f, 0.55f, Terrain_Noise(x / 120.0f, y / 120.0f, 13) + 0.4f * Terrain_Noise(x / 48.0f, y / 48.0f, 14));
	float h = 4.5f * patch * Terrain_Row(u / 72.0f + 0.7f * bend);

	h += 1.1f * (1.0f - 0.65f * patch) * Terrain_Row(u / 30.0f + 1.1f * bend + 0.35f * Terrain_Noise(x / 23.0f, y / 23.0f, 15));
	h *= high;

	/* Faint ripples, only here and there. */
	const float ripples = Terrain_Step(0.15f, 0.8f, Terrain_Noise(x / 40.0f, y / 40.0f, 18));

	if (ripples > 0.0f) {
		h += 0.09f * fminf(high, 1.0f) * ripples
			* sinf(2.0f * ALLEGRO_PI * (u / 8.0f + 1.6f * bend + 0.6f * Terrain_Noise(x / 13.0f, y / 13.0f, 16)));
	}

	return h;
}

static Colour
Terrain_SandColour(float x, float y, float light, float grain)
{
	static const Colour plain = { 182, 119, 55 }, pale = { 191, 127, 62 }, red = { 173, 109, 50 };	/* As in the game. */
	static const Colour bright = { 222, 163, 96 }, dark = { 136, 86, 34 };
	const float tone = Terrain_Fractal(x / 60.0f, y / 60.0f, 3, 100);
	Colour c = Terrain_Mix(plain, (tone > 0.0f) ? pale : red, fminf(fabsf(tone) * 1.3f, 1.0f));

	/* The shade is soft: the sky lights it. */
	c = (light > 0.0f) ? Terrain_Mix(c, bright, 0.85f * light) : Terrain_Mix(c, dark, 0.40f * (1.0f - expf(1.9f * light)));

	return Terrain_Shade(c, 1.0f + 0.085f * grain);
}

/* Spice lies on the sand in coarse grains, closer together and darker where it is thick.
 * The colours, and how much there is of each, are those of the game.
 */
static Colour
Terrain_AddSpice(Colour c, float x, float y, float spice, float light, float grain)
{
	static const Colour colour[5] = {
		{ 142, 44, 12 }, { 154, 56, 16 }, { 170, 73, 24 }, { 186, 93, 32 }, { 199, 109, 40 }
	};
	static const float thin[5] = { 0.00f, 0.02f, 0.30f, 0.86f, 1.00f };
	static const float thick[5] = { 0.16f, 0.25f, 0.69f, 0.95f, 1.00f };

	/* Which grain this is. */
	const float size = 0.95f;
	const float gx = (x + 0.55f * Terrain_Noise(x / 1.4f, y / 1.4f, 111)) / size;
	const float gy = (y + 0.55f * Terrain_Noise(x / 1.4f, y / 1.4f, 112)) / size;
	const int ix = (int)floorf(gx), iy = (int)floorf(gy);

	const float u = x * s_windx + y * s_windy, v = y * s_windx - x * s_windy;
	const float streak = Terrain_Fractal(u / 6.0f, v / 14.0f, 3, 113);
	const float share = 1.55f * spice + 0.30f * streak * Terrain_Step(0.0f, 0.4f, spice);

	if (Terrain_Hash(ix, iy, 117) >= share)
		return c;

	const float deep = Terrain_Step(0.55f, 0.95f, spice);
	const float which = Terrain_Hash(ix, iy, 118);
	int i = 0;

	while (i < 4 && which > thin[i] + (thick[i] - thin[i]) * deep)
		i++;

	return Terrain_Shade(Terrain_Mix(c, colour[i], 0.93f), 1.0f + 0.25f * light + 0.07f * grain);
}

/* One of the pictures of the ground, put down in overlapping patches from random places in
 * it, so that nothing repeats.  px and py are in pixels of the ground picture.
 */
static Colour
Terrain_Texture(enum Texture texture, int px, int py)
{
	const float size = 220.0f;
	const float gx = (px - 0.57735f * py) / size, gy = 1.1547f * py / size;
	const int ix = (int)floorf(gx), iy = (int)floorf(gy);
	const float fx = gx - ix, fy = gy - iy;
	const bool lower = (fx + fy > 1.0f);

	/* The three corners of the triangle round it, and how near each is. */
	const int corner[3][2] = { { ix + lower, iy + lower }, { ix + 1, iy }, { ix, iy + 1 } };
	const float near[3] = { lower ? fx + fy - 1.0f : 1.0f - fx - fy, lower ? 1.0f - fy : fx, lower ? 1.0f - fx : fy };
	Colour c = { 0.0f, 0.0f, 0.0f };
	float all = 0.0f;

	for (int i = 0; i < 3; i++) {
		const int cx = (int)(size * (corner[i][0] + 0.5f * corner[i][1])), cy = (int)(size * 0.866025f * corner[i][1]);
		const int room = TEXTURE_SIZE - 2 * 224;
		const int x = 224 + (int)(room * Terrain_Hash(corner[i][0], corner[i][1], 170 + 2 * texture)) + px - cx;
		const int y = 224 + (int)(room * Terrain_Hash(corner[i][0], corner[i][1], 171 + 2 * texture)) + py - cy;
		const float n = near[i] * near[i], w = n * n * n;

		if (x < 0 || y < 0 || x >= TEXTURE_SIZE || y >= TEXTURE_SIZE)
			continue;

		const unsigned char *p = s_texture[texture] + 3 * (TEXTURE_SIZE * y + x);

		c.r += w * p[0];
		c.g += w * p[1];
		c.b += w * p[2];
		all += w;
	}

	return (all > 0.0f) ? Terrain_Shade(c, 1.0f / all) : c;
}

/* Flat, dark gravel, all of one grey. */
static Colour
Terrain_RockColour(int px, int py, float x, float y, float light)
{
	static const Colour bright = { 140, 138, 132 }, dark = { 20, 20, 19 };
	const Colour c = Terrain_Shade(Terrain_Texture(TEXTURE_GRAVEL, px, py), 1.0f + 0.07f * Terrain_Fractal(x / 46.0f, y / 46.0f, 3, 120));

	return (light > 0.0f) ? Terrain_Mix(c, bright, 0.45f * light) : Terrain_Mix(c, dark, -0.55f * light);
}

/* From gfx/terrain.  Without the file it is a plain dark grey. */
static bool
Terrain_LoadTexture(enum Texture texture)
{
	static const char *name[NUM_TEXTURES] = { "gravel", "rock" };
	char path[1024];
	ALLEGRO_STATE state;

	if (s_texture[texture] != NULL)
		return true;

	s_texture[texture] = malloc(3 * TEXTURE_SIZE * TEXTURE_SIZE);
	if (s_texture[texture] == NULL)
		return false;

	memset(s_texture[texture], 60, 3 * TEXTURE_SIZE * TEXTURE_SIZE);
	snprintf(path, sizeof(path), "%s/gfx/terrain/%s.png", g_dune_data_dir, name[texture]);

	al_store_state(&state, ALLEGRO_STATE_NEW_BITMAP_PARAMETERS);
	al_set_new_bitmap_flags(ALLEGRO_MEMORY_BITMAP);
	ALLEGRO_BITMAP *bmp = al_load_bitmap(path);
	al_restore_state(&state);

	if (bmp == NULL || al_get_bitmap_width(bmp) != TEXTURE_SIZE || al_get_bitmap_height(bmp) != TEXTURE_SIZE) {
		fprintf(stderr, "Terrain: %s is missing or has the wrong size\n", path);
	} else {
		ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(bmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);

		for (int i = 0; reg != NULL && i < TEXTURE_SIZE * TEXTURE_SIZE; i++)
			memcpy(s_texture[texture] + 3 * i, (unsigned char *)reg->data + reg->pitch * (i / TEXTURE_SIZE) + 4 * (i % TEXTURE_SIZE), 3);

		if (reg != NULL)
			al_unlock_bitmap(bmp);
	}

	if (bmp != NULL)
		al_destroy_bitmap(bmp);

	return true;
}

static float
Terrain_MountainHeight(float x, float y)
{
	const float bx = x + 5.0f * Terrain_Noise(x / 16.0f, y / 16.0f, 51), by = y + 5.0f * Terrain_Noise(x / 16.0f, y / 16.0f, 52);

	return 12.0f * Terrain_Ridges(bx / 23.0f, by / 23.0f, 4, 53) + 0.7f * Terrain_Fractal(x / 2.4f, y / 2.4f, 2, 60);
}

static Colour
Terrain_MountainColour(int px, int py, float height, float light)
{
	static const Colour bright = { 146, 90, 26 }, dark = { 22, 13, 2 };
	const Colour c = Terrain_Shade(Terrain_Texture(TEXTURE_ROCK, px, py), 0.78f + 0.030f * height);

	return (light > 0.0f) ? Terrain_Mix(c, bright, 0.48f * light) : Terrain_Mix(c, dark, -0.72f * light);
}

static bool
Terrain_IsPaved(int tilex, int tiley)
{
	if (tilex < 0 || tiley < 0 || tilex >= MAP_SIZE_MAX || tiley >= MAP_SIZE_MAX)
		return true;

	const int icon = Terrain_IconIndex(s_tile[MAP_SIZE_MAX * tiley + tilex]);

	return icon < 0 || icon == NUM_LANDSCAPE || s_yard[MAP_SIZE_MAX * tiley + tilex];
}

/* Smooth cast concrete, a plate to a tile, standing a little above the rock.
 * x and y are within the tile; the open sides are those without concrete or a building beyond.
 */
static Colour
Terrain_ConcreteColour(int tilex, int tiley, float x, float y, const bool open[4], float grain)
{
	static const Colour plain = { 122, 120, 105 }, warm = { 128, 120, 98 }, stain = { 96, 92, 78 }, dust = { 158, 118, 74 };
	const float mx = TILE * tilex + x, my = TILE * tiley + y;
	const float left = x, up = y, right = TILE - x, down = TILE - y;
	const float cloud = Terrain_Fractal(mx / 38.0f, my / 38.0f, 4, 140);
	const float spot = Terrain_Fractal(mx / 9.0f, my / 9.0f, 3, 146);
	Colour c = Terrain_Mix(plain, warm, Terrain_Step(-0.5f, 0.5f, cloud));

	c = Terrain_Mix(c, stain, 0.40f * Terrain_Step(0.05f, 0.65f, spot - 0.4f * cloud));

	/* No two plates are quite the same. */
	float f = 1.0f + 0.07f * (Terrain_Hash(tilex, tiley, 150) - 0.5f) + 0.035f * cloud + 0.035f * grain;

	/* The seams: a thin soft groove, lit on the far side. */
	const float seam = fminf(fminf(left, right), fminf(up, down));

	f *= 1.0f - 0.17f * (1.0f - Terrain_Step(0.0f, 0.8f, seam));
	if (left < 1.5f || up < 1.5f)
		f *= 1.0f + 0.07f * Terrain_Step(0.4f, 1.0f, seam);

	/* The edge of the paving, rounded off, with sand blown up against it. */
	if (open[0]) f *= 1.0f + 0.24f * (1.0f - Terrain_Step(0.3f, 1.8f, left));
	if (open[1]) f *= 1.0f + 0.24f * (1.0f - Terrain_Step(0.3f, 1.8f, up));
	if (open[2]) f *= 1.0f - 0.38f * (1.0f - Terrain_Step(0.3f, 2.0f, right));
	if (open[3]) f *= 1.0f - 0.38f * (1.0f - Terrain_Step(0.3f, 2.0f, down));

	const float edge = fminf(fminf(open[0] ? left : 99.0f, open[1] ? up : 99.0f), fminf(open[2] ? right : 99.0f, open[3] ? down : 99.0f));

	c = Terrain_Mix(c, dust, 0.40f * (1.0f - Terrain_Step(0.0f, 7.0f, edge)) * Terrain_Step(-0.1f, 0.6f, spot));

	return Terrain_Shade(c, f);
}

/*--------------------------------------------------------------*/

/* How flat the sand has to be on a tile: next to spice, concrete and buildings it is. */
static float
Terrain_FlatTile(int tilex, int tiley)
{
	float flat = 0.0f;

	for (int y = tiley - 2; y <= tiley + 2; y++) {
		for (int x = tilex - 2; x <= tilex + 2; x++) {
			if (0 <= x && x < MAP_SIZE_MAX && 0 <= y && y < MAP_SIZE_MAX && s_flat[MAP_SIZE_MAX * y + x])
				flat = fmaxf(flat, (abs(x - tilex) <= 1 && abs(y - tiley) <= 1) ? 1.0f : 0.5f);
		}
	}

	return flat;
}

/* What the tile is made of, for each pixel of the game. */
static void
Terrain_ReadTile(int packed)
{
	const int icon = Terrain_IconIndex(s_tile[packed]);
	const int px = TILE * (packed % MAP_SIZE_MAX), py = TILE * (packed / MAP_SIZE_MAX);
	const enum LandscapeType type = (icon < 0 || icon == NUM_LANDSCAPE)
		? LST_CONCRETE_SLAB : Map_GetLandscapeType_BySpriteID(s_tile[packed], false);

	for (int i = 0; i < TILE * TILE; i++) {
		const int at = SIZE * (py + i / TILE) + px + i % TILE;
		const enum Ground g = (type == LST_CONCRETE_SLAB) ? GROUND_CONCRETE : s_ground[icon][i];
		bool rock = (g == GROUND_ROCK || g == GROUND_MOUNTAIN || g == GROUND_CONCRETE);
		bool mountain = (g == GROUND_MOUNTAIN);
		int spice = 0;

		if (g == GROUND_KEEP) {
			/* The edges between two kinds. */
			if (type == LST_SPICE) {
				spice = 170;
			} else if (type == LST_THICK_SPICE) {
				spice = 255;
			} else if (type != LST_BLOOM_FIELD) {
				rock = true;
				mountain = (type == LST_PARTIAL_MOUNTAIN);
			}
		}

		s_raw[MASK_ROCK][at] = rock ? 255 : 0;
		s_raw[MASK_MOUNTAIN][at] = mountain ? 255 : 0;
		s_raw[MASK_SPICE][at] = spice;
	}
}

static void
Terrain_SoftenTile(int packed)
{
	static const int radius[NUM_MASKS] = { 2, 1, 4 };
	const int px = TILE * (packed % MAP_SIZE_MAX), py = TILE * (packed / MAP_SIZE_MAX);

	for (int m = 0; m < NUM_MASKS; m++) {
		const int r = radius[m];

		for (int y = py; y < py + TILE; y++) {
			for (int x = px; x < px + TILE; x++) {
				int sum = 0;

				for (int j = -r; j <= r; j++) {
					const int sy = (y + j < 0) ? 0 : (y + j >= SIZE) ? SIZE - 1 : y + j;

					for (int i = -r; i <= r; i++) {
						const int sx = (x + i < 0) ? 0 : (x + i >= SIZE) ? SIZE - 1 : x + i;

						sum += s_raw[m][SIZE * sy + sx];
					}
				}

				s_mask[m][SIZE * y + x] = sum / ((2 * r + 1) * (2 * r + 1));
			}
		}
	}
}

static unsigned char
Terrain_Byte(float v)
{
	return (v <= 0.0f) ? 0 : (v >= 255.0f) ? 255 : (unsigned char)(v + 0.5f);
}

static void
Terrain_PaintTile(int packed)
{
	const int tilex = packed % MAP_SIZE_MAX, tiley = packed / MAP_SIZE_MAX;
	const int icon = Terrain_IconIndex(s_tile[packed]);
	const bool concrete = (icon == NUM_LANDSCAPE);
	const bool bloom = (NUM_LANDSCAPE - 2 <= icon && icon < NUM_LANDSCAPE);
	const bool open[4] = {
		!Terrain_IsPaved(tilex - 1, tiley), !Terrain_IsPaved(tilex, tiley - 1),
		!Terrain_IsPaved(tilex + 1, tiley), !Terrain_IsPaved(tilex, tiley + 1)
	};

	/* Those with something on them that shades this tile: a yard does not. */
	const bool shadedLeft = !open[0] && !(tilex > 0 && s_yard[MAP_SIZE_MAX * tiley + tilex - 1]);
	const bool shadedUp = !open[1] && !(tiley > 0 && s_yard[MAP_SIZE_MAX * (tiley - 1) + tilex]);

	/* One more than the tile, for the slopes. */
	float rock[FINE + 1][FINE + 1], mountain[FINE + 1][FINE + 1];
	float hsand[FINE + 1][FINE + 1], hmountain[FINE + 1][FINE + 1];
	float flat[3][3];

	for (int j = 0; j < PRESSED_FINE; j++)
		memset(s_pressedPixels + 4 * (PRESSED_SIZE * (PRESSED_FINE * tiley + j) + PRESSED_FINE * tilex), 0, 4 * PRESSED_FINE);

	if (icon < 0)
		return;

	for (int j = 0; j < 3; j++) {
		for (int i = 0; i < 3; i++)
			flat[j][i] = Terrain_FlatTile(tilex + i - 1, tiley + j - 1);
	}

	for (int j = 0; j <= FINE && !concrete; j++) {
		for (int i = 0; i <= FINE; i++) {
			const float x = TILE * tilex + (i + 0.5f) / DETAIL, y = TILE * tiley + (j + 0.5f) / DETAIL;

			/* Fray the edges, which hides the shapes of the tiles. */
			const float ex = x + 2.2f * Terrain_Noise(x / 7.0f, y / 7.0f, 71) + 1.0f * Terrain_Noise(x / 2.5f, y / 2.5f, 72);
			const float ey = y + 2.2f * Terrain_Noise(x / 7.0f, y / 7.0f, 73) + 1.0f * Terrain_Noise(x / 2.5f, y / 2.5f, 74);

			rock[j][i] = Terrain_Mask(MASK_ROCK, ex, ey);
			mountain[j][i] = Terrain_Mask(MASK_MOUNTAIN, ex, ey);
			hsand[j][i] = (rock[j][i] < 1.0f) ? Terrain_DuneHeight(x, y) : 0.0f;
			hmountain[j][i] = (mountain[j][i] > 0.0f) ? Terrain_MountainHeight(x, y) : 0.0f;
		}
	}

	for (int j = 0; j < FINE; j++) {
		unsigned char *out = s_pixels + 4 * (PICTURE_SIZE * (FINE * tiley + j) + FINE * tilex);

		for (int i = 0; i < FINE; i++, out += 4) {
			const float inx = (i + 0.5f) / DETAIL, iny = (j + 0.5f) / DETAIL;
			const float x = TILE * tilex + inx, y = TILE * tiley + iny;
			/* Two grains to a pixel of the game, whatever the detail. */
			const int gx = (FINE * tilex + i) * 2 / DETAIL, gy = (FINE * tiley + j) * 2 / DETAIL;
			const float grain = Terrain_Hash(gx, gy, 17) + Terrain_Hash(gx, gy, 19) - 1.0f;
			Colour c = { 0.0f, 0.0f, 0.0f };

			/* First as it is with the dunes pressed down, for pixels of that picture. */
			for (int pressed = (!concrete && i % PRESSED_STEP == 0 && j % PRESSED_STEP == 0 && rock[j][i] < 0.60f) ? 1 : 0; pressed >= 0; pressed--) {
			if (concrete) {
				c = Terrain_ConcreteColour(tilex, tiley, inx, iny, open, grain);
			} else {
				const float r = Terrain_Step(0.40f, 0.60f, rock[j][i]);
				const float m = Terrain_Step(0.35f, 0.65f, mountain[j][i]);

				if (r < 1.0f) {
					const float lie = 1.0f - 0.94f * Terrain_BetweenTiles(flat[0], 3, inx / TILE + 0.5f, iny / TILE + 0.5f);
					const float spice = Terrain_Mask(MASK_SPICE, x, y);
					const float high = DETAIL * lie * (pressed ? 0.12f : 1.0f);
					float dx = high * (hsand[j][i + 1] - hsand[j][i]);
					float dy = high * (hsand[j + 1][i] - hsand[j][i]);
					float mound = 0.0f;

					if (bloom) {
						const float bx = inx - 8.0f, by = iny - 8.0f;

						const float wobble = 1.0f + 0.18f * Terrain_Noise(x / 4.0f, y / 4.0f, 75);

						mound = fmaxf(1.0f - (bx * bx + by * by) * wobble / (7.2f * 7.2f), 0.0f);
						dx -= 0.55f * bx * mound;
						dy -= 0.55f * by * mound;
					}

					const float light = Terrain_Light(dx, dy);

					c = Terrain_SandColour(x, y, light, grain);
					if (mound > 0.0f) {
						const Colour swollen = { 214, 138, 84 };

						c = Terrain_Mix(c, swollen, 0.5f * Terrain_Step(0.0f, 0.8f, mound));
					}

					if (spice > 0.0f)
						c = Terrain_AddSpice(c, x, y, spice, light, grain);

					/* The rock stands above the sand, and shades it. */
					c = Terrain_Shade(c, 1.0f - 0.28f * Terrain_Step(0.25f, 0.9f, Terrain_Mask(MASK_ROCK, x - 1.3f, y - 1.3f)));
				}

				if (r > 0.0f) {
					/* Low, with an edge towards the sand. */
					const float rim = 1.6f * DETAIL;
					const float light = Terrain_Light(
							rim * (fminf(rock[j][i + 1], 0.95f) - fminf(rock[j][i], 0.95f)),
							rim * (fminf(rock[j + 1][i], 0.95f) - fminf(rock[j][i], 0.95f)));
					Colour k = Terrain_RockColour(FINE * tilex + i, FINE * tiley + j, x, y, light);

					if (m < 1.0f)
						k = Terrain_Shade(k, 1.0f - 0.55f * Terrain_Step(0.2f, 0.9f, Terrain_Mask(MASK_MOUNTAIN, x - 2.5f, y - 2.5f)));

					c = Terrain_Mix(c, k, r);
				}

				/* An outline where the sand meets the gravel, and sand heaped up along it. */
				if (rock[j][i] > 0.0f && rock[j][i] < 1.0f && m < 1.0f) {
					static const Colour line = { 112, 71, 26 }, heap = { 206, 146, 82 };
					const float at = rock[j][i];

					c = Terrain_Mix(c, heap, 0.45f * Terrain_Step(0.01f, 0.12f, at) * (1.0f - Terrain_Step(0.14f, 0.26f, at)));
					c = Terrain_Mix(c, line, 0.75f * Terrain_Step(0.20f, 0.36f, at) * (1.0f - Terrain_Step(0.56f, 0.78f, at)));
				}

				if (m > 0.0f) {
					const float rim = 5.0f * DETAIL;
					const float light = Terrain_Light(
							0.42f * DETAIL * (hmountain[j][i + 1] - hmountain[j][i]) + rim * (mountain[j][i + 1] - mountain[j][i]),
							0.42f * DETAIL * (hmountain[j + 1][i] - hmountain[j][i]) + rim * (mountain[j + 1][i] - mountain[j][i]));

					c = Terrain_Mix(c, Terrain_MountainColour(FINE * tilex + i, FINE * tiley + j, hmountain[j][i], light), m);
				}

				/* The shadow of paving at the left and above. */
				if (shadedLeft && inx < 2.5f)
					c = Terrain_Shade(c, 0.58f + 0.42f * Terrain_Step(0.0f, 2.5f, inx));
				if (shadedUp && iny < 2.5f)
					c = Terrain_Shade(c, 0.58f + 0.42f * Terrain_Step(0.0f, 2.5f, iny));
			}

			if (pressed) {
				const float sand = 1.0f - Terrain_Step(0.0f, 0.40f, rock[j][i]);
				unsigned char *to = s_pressedPixels
					+ 4 * (PRESSED_SIZE * (PRESSED_FINE * tiley + j / PRESSED_STEP) + PRESSED_FINE * tilex + i / PRESSED_STEP);

				to[0] = Terrain_Byte(c.r * sand);
				to[1] = Terrain_Byte(c.g * sand);
				to[2] = Terrain_Byte(c.b * sand);
				to[3] = Terrain_Byte(255.0f * sand);
			}
			}

			out[0] = Terrain_Byte(c.r);
			out[1] = Terrain_Byte(c.g);
			out[2] = Terrain_Byte(c.b);
			out[3] = 255;
		}
	}
}

typedef struct Job {
	void (*func)(int packed);
	int first, step;
} Job;

static void
Terrain_DoJob(const Job *job)
{
	for (int i = job->first; i < NUM_TILES; i += job->step) {
		if (s_now[i])
			job->func(i);
	}
}

static void *
Terrain_Thread(ALLEGRO_THREAD *thread, void *arg)
{
	VARIABLE_NOT_USED(thread);
	Terrain_DoJob(arg);
	return NULL;
}

/* For each tile in s_now; each only writes its own part.  On several processors, one for every
 * perThread tiles.
 */
static void
Terrain_ForTiles(void (*func)(int packed), int num, int perThread)
{
	const int cpus = al_get_cpu_count();
	const int most = (cpus < MAX_THREADS) ? cpus : MAX_THREADS;
	const int wanted = num / perThread;
	const int count = (wanted < 2 || most < 2) ? 1 : (wanted < most) ? wanted : most;
	ALLEGRO_THREAD *thread[MAX_THREADS] = { NULL };
	Job job[MAX_THREADS];

	for (int i = 0; i < count; i++) {
		job[i].func = func;
		job[i].first = i;
		job[i].step = count;

		if (i > 0) {
			thread[i] = al_create_thread(Terrain_Thread, &job[i]);
			if (thread[i] != NULL)
				al_start_thread(thread[i]);
		}
	}

	for (int i = 0; i < count; i++) {
		if (thread[i] == NULL) {
			Terrain_DoJob(&job[i]);
		}
	}

	for (int i = 1; i < count; i++) {
		if (thread[i] != NULL) {
			al_join_thread(thread[i], NULL);
			al_destroy_thread(thread[i]);
		}
	}
}

/* Before the tiles are set in each frame. */
void
Terrain_Begin(void)
{
	/* When it started tells one game from the next, besides the map.  (Not the map as it is now:
	 * spice changes that, and painting all of it anew takes a second.)
	 */
	static int64_t s_madeAt = -1;
	const uint32 hash = g_scenario.mapSeed;

	if (s_made && hash == s_madeFor && s_madeAt == g_tickScenarioStart)
		return;

	if (s_picture == NULL) {
		const int flags = al_get_new_bitmap_flags();

		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR);
		s_picture = al_create_bitmap(PICTURE_SIZE, PICTURE_SIZE);
		s_pressed = al_create_bitmap(PRESSED_SIZE, PRESSED_SIZE);
		s_rock = al_create_bitmap(SIZE, SIZE);
		al_set_new_bitmap_flags(flags);
	}

	if (s_pixels == NULL)
		s_pixels = calloc(4, PICTURE_SIZE * PICTURE_SIZE);

	if (s_pressedPixels == NULL)
		s_pressedPixels = calloc(4, PRESSED_SIZE * PRESSED_SIZE);

	if (s_rockPixels == NULL)
		s_rockPixels = calloc(4, SIZE * SIZE);

	bool enough = (s_picture != NULL && s_pixels != NULL && s_pressedPixels != NULL && Terrain_LoadTexture(TEXTURE_GRAVEL) && Terrain_LoadTexture(TEXTURE_ROCK));

	for (int m = 0; m < NUM_MASKS; m++) {
		if (s_raw[m] == NULL)
			s_raw[m] = calloc(1, SIZE * SIZE);

		if (s_mask[m] == NULL)
			s_mask[m] = calloc(1, SIZE * SIZE);

		enough = enough && s_raw[m] != NULL && s_mask[m] != NULL;
	}

	if (!enough)
		return;

	s_seed = g_scenario.mapSeed;
	Terrain_PlanDunes();

	for (int i = 0; i < MAP_SIZE_MAX * MAP_SIZE_MAX; i++) {
		s_tile[i] = NO_TILE;
		s_dirty[i] = false;
		s_waiting[i] = false;
		s_flat[i] = false;
		s_yard[i] = false;
	}

	s_madeFor = hash;
	s_madeAt = g_tickScenarioStart;
	s_made = true;
}

/* The tiles round one have to be painted again. */
static void
Terrain_Touch(int tilex, int tiley, int distance)
{
	for (int y = tiley - distance; y <= tiley + distance; y++) {
		for (int x = tilex - distance; x <= tilex + distance; x++) {
			if (0 <= x && x < MAP_SIZE_MAX && 0 <= y && y < MAP_SIZE_MAX)
				s_dirty[MAP_SIZE_MAX * y + x] = true;
		}
	}
}

/* What the game shows on a tile, which may be other than ground. */
void
Terrain_SetTile(int packed, uint16 iconID)
{
	if (!s_made)
		return;

	const bool yard = (s_yard[packed] && s_yardIcon[packed] == iconID) || (s_tile[packed] != iconID && Terrain_IsYard(iconID));

	/* Gravel goes under a yard, so that its edges meet the same all round. */
	if (yard) {
		s_yardIcon[packed] = iconID;
		iconID = g_landscapeSpriteID + 16;
	}

	if (s_tile[packed] == iconID && s_yard[packed] == yard)
		return;

	/* One picture of a building for another, as its lights blink: nothing changes for the ground. */
	if (s_tile[packed] != NO_TILE && s_yard[packed] == yard
			&& Terrain_IconIndex(s_tile[packed]) < 0 && Terrain_IconIndex(iconID) < 0) {
		s_tile[packed] = iconID;
		return;
	}

	const int tilex = packed % MAP_SIZE_MAX, tiley = packed / MAP_SIZE_MAX;

	s_tile[packed] = iconID;
	s_yard[packed] = yard;
	Terrain_ReadTile(packed);
	Terrain_Touch(tilex, tiley, 1);

	const int icon = Terrain_IconIndex(iconID);
	bool flat = (icon < 0 || icon == NUM_LANDSCAPE || yard);

	if (!flat) {
		const enum LandscapeType type = Map_GetLandscapeType_BySpriteID(iconID, false);

		flat = (type == LST_SPICE || type == LST_THICK_SPICE || type == LST_BLOOM_FIELD);
	}

	/* It stays flat after that, so that no dunes come up behind a harvester. */
	if (!flat || s_flat[packed])
		return;

	s_flat[packed] = true;
	Terrain_Touch(tilex, tiley, 3);
}

/* From the pixels to the picture, a square of tiles. */
static void
Terrain_Upload(ALLEGRO_BITMAP *picture, const unsigned char *pixels, int detail, int tilex, int tiley, int tiles)
{
	const int x = detail * TILE * tilex, y = detail * TILE * tiley, w = detail * TILE * tiles;
	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap_region(picture, x, y, w, w, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

	if (reg == NULL)
		return;

	for (int j = 0; j < w; j++)
		memcpy((unsigned char *)reg->data + reg->pitch * j, pixels + 4 * (detail * SIZE * (y + j) + x), 4 * w);

	al_unlock_bitmap(picture);
}

static void
Terrain_PaintRockMask(int packed)
{
	const int px = TILE * (packed % MAP_SIZE_MAX), py = TILE * (packed / MAP_SIZE_MAX);

	for (int y = py; y < py + TILE; y++) {
		for (int x = px; x < px + TILE; x++) {
			unsigned char *p = s_rockPixels + 4 * (SIZE * y + x);
			const int sum = s_mask[MASK_ROCK][SIZE * y + x] + s_mask[MASK_MOUNTAIN][SIZE * y + x];

			p[0] = p[1] = p[2] = 255;
			p[3] = (sum > 255) ? 255 : sum;
		}
	}
}

/* With more than this, a new map say, all are painted at once.  Otherwise this many in a frame:
 * a tile takes over a millisecond, and a spice bloom changes well over a hundred.
 */
#define PAINT_ALL 1500
#define PAINT_PER_FRAME 24

/* After the tiles are set: paint those that changed. */
void
Terrain_End(void)
{
	static int s_next = 0;
	int num = 0, waiting = 0;

	if (!s_made)
		return;

	for (int i = 0; i < NUM_TILES; i++) {
		s_now[i] = s_dirty[i];
		if (s_dirty[i]) {
			s_waiting[i] = true;
			num++;
		}
		if (s_waiting[i])
			waiting++;
	}

	if (waiting == 0)
		return;

	/* The masks of all of them first, as a tile looks at those of its neighbours. */
	if (num > 0)
		Terrain_ForTiles(Terrain_SoftenTile, num, 24);

	memset(s_dirty, 0, sizeof(s_dirty));

	const bool all = (waiting > PAINT_ALL);
	const int most = all ? NUM_TILES : PAINT_PER_FRAME;
	const int first = s_next;

	/* Go on from where the last frame stopped, so that every tile gets its turn. */
	memset(s_now, 0, sizeof(s_now));
	num = 0;
	for (int k = 0; k < NUM_TILES && num < most; k++) {
		const int i = (first + k) % NUM_TILES;

		if (s_waiting[i]) {
			s_waiting[i] = false;
			s_now[i] = true;
			s_next = (i + 1) % NUM_TILES;
			num++;
		}
	}

	Terrain_ForTiles(Terrain_PaintTile, num, 2);
	if (s_rockPixels != NULL)
		Terrain_ForTiles(Terrain_PaintRockMask, num, 24);

	/* One by one, unless it is the whole map. */
	for (int i = 0; i < NUM_TILES; i++) {
		if (!all && !s_now[i])
			continue;

		const int tilex = all ? 0 : i % MAP_SIZE_MAX, tiley = all ? 0 : i / MAP_SIZE_MAX;
		const int tiles = all ? MAP_SIZE_MAX : 1;

		Terrain_Upload(s_picture, s_pixels, DETAIL, tilex, tiley, tiles);
		if (s_pressed != NULL)
			Terrain_Upload(s_pressed, s_pressedPixels, TERRAIN_PRESSED_DETAIL, tilex, tiley, tiles);
		if (s_rock != NULL && s_rockPixels != NULL)
			Terrain_Upload(s_rock, s_rockPixels, 1, tilex, tiley, tiles);

		if (all)
			break;
	}
}

void
Terrain_DrawTile(int tilex, int tiley, int x, int y)
{
	al_draw_scaled_bitmap(s_picture, FINE * tilex, FINE * tiley, FINE, FINE, x, y, TILE, TILE, 0);
}

ALLEGRO_BITMAP *
Terrain_GetPressed(void)
{
	return s_made ? s_pressed : NULL;
}

bool
Terrain_DrawRockMask(int x, int y, unsigned char r, unsigned char g, unsigned char b, unsigned char alpha)
{
	if (!g_detailed_terrain || !s_made || s_rock == NULL || s_rockPixels == NULL)
		return false;

	al_draw_tinted_bitmap(s_rock, al_map_rgba(r, g, b, alpha), x, y, 0);
	return true;
}

/* The display goes away, and the pictures with it. */
void
Terrain_Uninit(void)
{
	al_destroy_bitmap(s_picture);
	al_destroy_bitmap(s_pressed);
	al_destroy_bitmap(s_rock);
	free(s_pixels);
	free(s_pressedPixels);
	free(s_rockPixels);

	for (int i = 0; i < NUM_TEXTURES; i++) {
		free(s_texture[i]);
		s_texture[i] = NULL;
	}


	for (int m = 0; m < NUM_MASKS; m++) {
		free(s_raw[m]);
		free(s_mask[m]);
		s_raw[m] = s_mask[m] = NULL;
	}

	s_picture = s_pressed = s_rock = NULL;
	s_pixels = s_pressedPixels = s_rockPixels = NULL;
	s_made = false;
}
