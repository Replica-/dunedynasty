/** @file src/relief.c Shadows that buildings cast on the ground, in their own shapes.
 *
 * How high each part of a building stands is worked out when the game starts, from
 * the pictures in the player's own Dune II files: what is not bare ground stands up,
 * and is highest in the middle.  Buildings are worked out whole, so there are no
 * seams between tiles.
 *
 * A shadow is drawn as slices of the building, each a little higher than the last
 * and further along the shadow.  The building itself is not touched.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <allegro5/allegro.h>

#include "relief.h"

#define ATLAS_SIZE 1024
#define MAX_SIDE 50          /* The biggest building, with a border. */
#define NUM_ICONS 512

typedef struct Region {
	short x, y;
	bool made;               /* Its heights are known. */
	bool flat;               /* It is to have none. */
} Region;

typedef float Plane[MAX_SIDE][MAX_SIDE];

static ALLEGRO_BITMAP *s_atlas = NULL;
static ALLEGRO_SHADER *s_shader = NULL;
static Region s_icons[NUM_ICONS];

/* While the maps are made. */
static const unsigned char *s_pal;
static unsigned char *s_pixels;
static bool s_ground[256];
static int s_numPlaced;

static const char s_frag[] =
	"#ifdef GL_ES\n"
	"precision mediump float;\n"
	"#endif\n"
	"uniform sampler2D al_tex;\n"
	"uniform float u_alpha;\n"
	"varying vec4 varying_color;\n"               /* Its alpha: how high this slice is. */
	"varying vec2 varying_texcoord;\n"
	"void main() {\n"
	"	if (texture2D(al_tex, varying_texcoord).a < varying_color.a) discard;\n"
	"	gl_FragColor = vec4(0.0, 0.0, 0.0, u_alpha);\n"
	"}\n";

/*--------------------------------------------------------------*/

void
Relief_InitBegin(const unsigned char *pal)
{
	Relief_Uninit();

	s_pal = pal;
	s_pixels = calloc(4 * ATLAS_SIZE, ATLAS_SIZE);
	s_numPlaced = 0;
	memset(s_ground, 0, sizeof(s_ground));
}

void
Relief_InitGround(const unsigned char *pixels, int stride, int w, int h)
{
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++)
			s_ground[pixels[y * stride + x]] = true;
	}
}

void
Relief_InitFlat(int iconID)
{
	if (0 <= iconID && iconID < NUM_ICONS)
		s_icons[iconID].flat = true;
}

/* Ground, or the shadow that is painted on it: olive grey, and not light. */
static bool
Relief_IsGround(unsigned char c)
{
	const unsigned char *rgb = &s_pal[3 * c];

	return c == 0 || s_ground[c] || (rgb[0] == rgb[1] && rgb[2] < rgb[0] && rgb[0] < 130);
}

/* A dome over what is solid: 0 along the outline, rising to a flat top. */
static void
Relief_Dome(Plane z, bool solid[MAX_SIDE][MAX_SIDE], int w, int h)
{
	static Plane next;

	for (int i = 0; i < 60; i++) {
		for (int y = 1; y <= h; y++) {
			for (int x = 1; x <= w; x++)
				next[y][x] = solid[y][x] ? (z[y - 1][x] + z[y + 1][x] + z[y][x - 1] + z[y][x + 1]) * 0.25f + 0.25f : 0.0f;
		}

		for (int y = 1; y <= h; y++)
			memcpy(&z[y][1], &next[y][1], w * sizeof(float));
	}

	for (int y = 1; y <= h; y++) {
		for (int x = 1; x <= w; x++)
			z[y][x] = sqrtf(z[y][x]);
	}
}

void
Relief_InitBuilding(const uint16 *iconIDs, int tilesWide, int tilesHigh, const unsigned char *pixels, int stride)
{
	static Plane z;
	static bool solid[MAX_SIDE][MAX_SIDE], stands[MAX_SIDE][MAX_SIDE];
	const int w = 16 * tilesWide, h = 16 * tilesHigh;

	if (s_pixels == NULL || w > MAX_SIDE - 2 || h > MAX_SIDE - 2)
		return;

	memset(z, 0, sizeof(z));
	memset(solid, 0, sizeof(solid));
	memset(stands, 0, sizeof(stands));

	for (int y = 1; y <= h; y++) {
		for (int x = 1; x <= w; x++)
			stands[y][x] = !Relief_IsGround(pixels[(y - 1) * stride + x - 1]);
	}

	/* Without the odd pixel of gravel. */
	for (int y = 1; y <= h; y++) {
		for (int x = 1; x <= w; x++) {
			int n = 0;

			for (int i = -1; i <= 1; i++) {
				for (int j = -1; j <= 1; j++)
					n += stands[y + i][x + j];
			}

			solid[y][x] = stands[y][x] && n >= 4;
		}
	}

	Relief_Dome(z, solid, w, h);

	float highest = 0.01f;
	for (int y = 1; y <= h; y++) {
		for (int x = 1; x <= w; x++)
			highest = fmaxf(highest, z[y][x]);
	}

	for (int i = 0; i < tilesWide * tilesHigh; i++) {
		const int perRow = ATLAS_SIZE / 18;

		if (iconIDs[i] >= NUM_ICONS || s_numPlaced >= perRow * perRow)
			continue;

		Region *r = &s_icons[iconIDs[i]];

		/* Many states share tiles; the first to use one decides. */
		if (r->made || r->flat)
			continue;

		r->x = (short)(1 + 18 * (s_numPlaced % perRow));
		r->y = (short)(1 + 18 * (s_numPlaced / perRow));
		r->made = true;
		s_numPlaced++;

		for (int ty = 0; ty < 16; ty++) {
			for (int tx = 0; tx < 16; tx++) {
				const int x = 16 * (i % tilesWide) + tx + 1;
				const int y = 16 * (i / tilesWide) + ty + 1;

				/* Walls go straight up, and roofs rise from them. */
				if (solid[y][x])
					s_pixels[4 * ((r->y + ty) * ATLAS_SIZE + r->x + tx) + 3]
						= (unsigned char)(255.0f * (0.35f + 0.65f * z[y][x] / highest));
			}
		}
	}
}

static ALLEGRO_BITMAP *
Relief_Upload(const unsigned char *pixels)
{
	const int flags = al_get_new_bitmap_flags();

	al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP);
	ALLEGRO_BITMAP *bmp = al_create_bitmap(ATLAS_SIZE, ATLAS_SIZE);
	al_set_new_bitmap_flags(flags);

	if (bmp == NULL)
		return NULL;

	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(bmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

	if (reg == NULL) {
		al_destroy_bitmap(bmp);
		return NULL;
	}

	for (int y = 0; y < ATLAS_SIZE; y++)
		memcpy((unsigned char *)reg->data + reg->pitch * y, &pixels[4 * ATLAS_SIZE * y], 4 * ATLAS_SIZE);
	al_unlock_bitmap(bmp);
	return bmp;
}

void
Relief_InitEnd(void)
{
	if (s_pixels == NULL)
		return;

	s_atlas = Relief_Upload(s_pixels);
	free(s_pixels);
	s_pixels = NULL;

	s_shader = al_create_shader(ALLEGRO_SHADER_GLSL);
	if (s_shader != NULL
			&& al_attach_shader_source(s_shader, ALLEGRO_VERTEX_SHADER,
				al_get_default_shader_source(ALLEGRO_SHADER_GLSL, ALLEGRO_VERTEX_SHADER))
			&& al_attach_shader_source(s_shader, ALLEGRO_PIXEL_SHADER, s_frag)
			&& al_build_shader(s_shader))
		return;

	fprintf(stderr, "Buildings have plain shadows, the shader failed to build:\n%s\n",
			(s_shader != NULL) ? al_get_shader_log(s_shader) : "al_create_shader() failed");

	if (s_shader != NULL)
		al_destroy_shader(s_shader);
	s_shader = NULL;
}

void
Relief_Uninit(void)
{
	if (s_atlas != NULL)
		al_destroy_bitmap(s_atlas);
	if (s_shader != NULL)
		al_destroy_shader(s_shader);
	free(s_pixels);

	s_atlas = NULL;
	s_shader = NULL;
	s_pixels = NULL;
	memset(s_icons, 0, sizeof(s_icons));
}

/*--------------------------------------------------------------*/

bool
Relief_DrawShadow(const uint16 *iconIDs, int tilesWide, int tilesHigh, int x, int y, float dx, float dy, float alpha)
{
	bool any = false;

	if (s_atlas == NULL || s_shader == NULL)
		return false;

	for (int i = 0; i < tilesWide * tilesHigh; i++)
		any |= (iconIDs[i] < NUM_ICONS && s_icons[iconIDs[i]].made);

	if (!any || !al_use_shader(s_shader))
		return false;

	const int steps = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));

	al_set_shader_float("u_alpha", alpha);
	al_hold_bitmap_drawing(true);

	for (int s = 1; s <= steps; s++) {
		const float high = (float)s / steps;
		const ALLEGRO_COLOR slice = al_map_rgba_f(1.0f, 1.0f, 1.0f, high - 0.002f);

		for (int i = 0; i < tilesWide * tilesHigh; i++) {
			if (iconIDs[i] >= NUM_ICONS || !s_icons[iconIDs[i]].made)
				continue;

			al_draw_tinted_bitmap_region(s_atlas, slice, s_icons[iconIDs[i]].x, s_icons[iconIDs[i]].y, 16, 16,
					floorf(x + 16 * (i % tilesWide) + dx * high), floorf(y + 16 * (i / tilesWide) + dy * high), 0);
		}
	}

	al_hold_bitmap_drawing(false);
	al_use_shader(NULL);
	return true;
}
