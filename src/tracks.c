/** @file src/tracks.c The marks vehicles press into the sand.
 *
 * Wheels and tracks leave two ruts, with the pattern of the tread in them.  They
 * are lit as the dunes are, from the upper left, so they look pressed into the
 * sand: the near wall is in the shade and the far one catches the light.  The
 * sand then runs back in: first the tread goes, then the ruts.  The sand is firm
 * here and loose there, so a rut is clear in one place and hardly there in another.
 *
 * Dunes are pressed down where a vehicle goes over them, and slowly blow up again.
 *
 * Only for show: the game knows nothing of them.
 */

#include <allegro5/allegro.h>
#include <allegro5/allegro_primitives.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "os/math.h"

#include "tracks.h"

#include "gui/gui.h"
#include "gui/widget.h"
#include "map.h"
#include "newui/viewport.h"
#include "opendune.h"
#include "pool/pool.h"
#include "pool/pool_unit.h"
#include "sprites.h"
#include "table/widgetinfo.h"
#include "terrain.h"
#include "timer/timer.h"
#include "tools/coord.h"
#include "unit.h"
#include "video/video_a5.h"

enum {
	NUM_ANGLES = 32,        /* In half a turn: the marks are the same both ways. */
	CELL = 26,              /* Pixels of the game. */
	DETAIL = 4,             /* Pixels of the picture to one of the game. */
	MAX_MARKS = 8192,
	SPACING = 4             /* Pixels of the game from one mark to the next; a whole number of treads. */
};

#define LOWER       2.0f        /* Pixels of the game: the ruts are where the wheels are, not the middle of the picture. */
#define TREAD_STAY  (60 * 5)    /* The tread is sharp this long... */
#define TREAD_GONE  (60 * 22)   /* ... and gone by now. */
#define RUT_STAY    (60 * 10)   /* The ruts start to fill in... */
#define RUT_GONE    (60 * 50)   /* ... and the sand is smooth again. */

enum TrackKind { TRACK_WHEELS, TRACK_TANK, TRACK_HEAVY, NUM_TRACK_KINDS };

static const struct {
	float gauge;    /* From the middle to the middle of a rut. */
	float half;     /* Half the width of a rut. */
	float pitch;    /* Length of a tread. */
	float depth;
} s_kind[NUM_TRACK_KINDS] = {
	{ 3.6f, 0.50f, 1.0f, 0.50f },
	{ 4.4f, 0.85f, 2.0f, 0.66f },
	{ 5.3f, 1.05f, 2.0f, 0.76f },
};

typedef struct Mark {
	float x, y;     /* In pixels of the game, on the map. */
	uint8 angle;
	uint8 kind;
	float deep[2];  /* How well each rut shows, 0 to 1. */
	int64_t made;
} Mark;

typedef struct Driver {
	bool known;
	uint8 type;
	float x, y;     /* Of the last mark. */
	float angle;
	bool turned;    /* The angle is that of a mark. */
} Driver;

static ALLEGRO_BITMAP *s_atlas;     /* Angles across; for each kind the two ruts with the tread, then without. */
static Mark s_marks[MAX_MARKS];
static int s_num, s_next;
static Driver s_driver[UNIT_INDEX_MAX_RAISED];
static int64_t s_scenarioStart = -1;
static int64_t s_lastTime;

/* How high the sand is, u along the ruts and v across them. */
static float
Tracks_Height(enum TrackKind kind, bool tread, float gauge, float u, float v)
{
	const float d = fabsf(fabsf(v) - gauge), half = s_kind[kind].half;
	const float soft = tread ? 0.30f : 0.55f;
	const float in = 1.0f / (1.0f + expf((d - half) / (0.5f * soft)));
	const float rim = expf(-(d - half - 0.55f) * (d - half - 0.55f) / (2.0f * 0.45f * 0.45f));
	float h = -in + 0.30f * rim;

	if (tread) {
		/* Bars across for tracks; for tyres they slant. */
		const float slant = (kind == TRACK_WHEELS) ? 0.5f * d : 0.0f;
		const float bar = cosf(2.0f * ALLEGRO_PI * (u + slant) / s_kind[kind].pitch);

		h += in * 0.34f * (0.5f + 0.5f * tanhf(2.2f * bar));
	}

	return h * s_kind[kind].depth;
}

static bool
Tracks_MakeAtlas(void)
{
	if (s_atlas != NULL)
		return true;

	const int size = CELL * DETAIL;
	const int w = size * NUM_ANGLES, h = size * 4 * NUM_TRACK_KINDS;

	s_atlas = al_create_bitmap(w, h);
	if (s_atlas == NULL)
		return false;

	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(s_atlas, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);
	if (reg == NULL) {
		al_destroy_bitmap(s_atlas);
		s_atlas = NULL;
		return false;
	}

	for (int py = 0; py < h; py++) {
		unsigned char *out = (unsigned char *)reg->data + reg->pitch * py;
		const enum TrackKind kind = (enum TrackKind)(py / size / 4);
		const bool tread = (py / size) % 4 < 2;
		const float side = (py / size) % 2 == 0 ? -1.0f : 1.0f;

		for (int px = 0; px < w; px++, out += 4) {
			const float a = ALLEGRO_PI * (px / size) / NUM_ANGLES;
			const float c = cosf(a), s = sinf(a);
			const float x = (px % size + 0.5f) / DETAIL - CELL / 2, y = (py % size + 0.5f) / DETAIL - CELL / 2;
			const float u = x * c + y * s, v = -x * s + y * c;

			/* Vehicles are seen a little from the front, so going across the
			 * screen the ruts are nearer each other.
			 */
			const float gauge = s_kind[kind].gauge * (1.0f - 0.3f * fabsf(c));

			/* Marks run into each other: two always add up to one. */
			const float part = 1.0f - fabsf(u) / SPACING;

			if (part <= 0.0f || v * side <= 0.0f || fabsf(v) > s_kind[kind].gauge + s_kind[kind].half + 2.0f) {
				memset(out, 0, 4);
				continue;
			}

			const float e = 0.15f, here = Tracks_Height(kind, tread, gauge, u, v);
			const float hu = (Tracks_Height(kind, tread, gauge, u + e, v) - here) / e;
			const float hv = (Tracks_Height(kind, tread, gauge, u, v + e) - here) / e;
			const float slope = 0.7071f * ((hu * c - hv * s) + (hu * s + hv * c));
			const float light = tanhf(0.85f * slope);

			/* The floor is pressed down hard, and a little darker for it. */
			const float dark = 0.40f * max(-light, 0.0f) + 0.10f * clamp(0.0f, -here, 1.0f);
			const float bright = 0.27f * max(light, 0.0f);
			const float alpha = part * (dark + bright);
			const float k = (dark + bright > 0.0f) ? bright / (dark + bright) : 0.0f;

			/* Brown shade and sunlit sand; colours are multiplied by alpha. */
			out[0] = (unsigned char)(alpha * (62.0f + k * (255.0f - 62.0f)) + 0.5f);
			out[1] = (unsigned char)(alpha * (34.0f + k * (222.0f - 34.0f)) + 0.5f);
			out[2] = (unsigned char)(alpha * (12.0f + k * (150.0f - 12.0f)) + 0.5f);
			out[3] = (unsigned char)(alpha * 255.0f + 0.5f);
		}
	}

	al_unlock_bitmap(s_atlas);
	return true;
}

/* The display goes away, and the picture with it. */
void
Tracks_Uninit(void)
{
	al_destroy_bitmap(s_atlas);
	s_atlas = NULL;
}

bool
Tracks_Replaces(uint16 iconID)
{
	if (!g_detailed_terrain)
		return false;

	return g_iconMap[g_iconMap[ICM_ICONGROUP_SAND_TRACKS]] <= iconID
		&& iconID < g_iconMap[g_iconMap[ICM_ICONGROUP_SAND_TRACKS]] + 8;
}

static bool
Tracks_IsSand(uint16 packed)
{
	switch (Map_GetLandscapeType(packed)) {
		case LST_NORMAL_SAND:
		case LST_PARTIAL_DUNE:
		case LST_ENTIRELY_DUNE:
		case LST_SPICE:
		case LST_THICK_SPICE:
			return true;

		default:
			return false;
	}
}

static int
Tracks_KindOf(const Unit *u)
{
	switch (u->o.type) {
		case UNIT_TRIKE:
		case UNIT_RAIDER_TRIKE:
		case UNIT_QUAD:
			return TRACK_WHEELS;

		case UNIT_LAUNCHER:
		case UNIT_DEVIATOR:
		case UNIT_TANK:
		case UNIT_SONIC_TANK:
			return TRACK_TANK;

		case UNIT_SIEGE_TANK:
		case UNIT_DEVASTATOR:
		case UNIT_HARVESTER:
		case UNIT_MCV:
			return TRACK_HEAVY;

		default:
			return -1;
	}
}

/* Smooth noise over the map, 0 to 1. */
static float
Tracks_Noise(float x, float y, uint32 seed)
{
	const float fx = floorf(x), fy = floorf(y);
	float n[4];

	for (int i = 0; i < 4; i++) {
		uint32 h = (uint32)((int)fx + (i & 1)) * 0x9E3779B1u ^ (uint32)((int)fy + (i >> 1)) * 0x85EBCA6Bu ^ seed;

		h ^= h >> 15; h *= 0x2C1B3C6Du;
		h ^= h >> 12; h *= 0x297A2D39u;
		h ^= h >> 15;
		n[i] = (h & 0xFFFF) / 65535.0f;
	}

	const float u = (x - fx) * (x - fx) * (3.0f - 2.0f * (x - fx)), v = (y - fy) * (y - fy) * (3.0f - 2.0f * (y - fy));

	return (n[0] + (n[1] - n[0]) * u) * (1.0f - v) + (n[2] + (n[3] - n[2]) * u) * v;
}

/* How deep the sand gives way at a place: firm in patches, loose in others. */
static float
Tracks_Depth(float x, float y)
{
	const float n = 0.62f * Tracks_Noise(x / 27.0f, y / 27.0f, 11) + 0.38f * Tracks_Noise(x / 9.0f, y / 9.0f, 23);
	const float t = clamp(0.0f, (n - 0.27f) / 0.48f, 1.0f);

	return 0.04f + 0.66f * t * t * (3.0f - 2.0f * t);
}

static void
Tracks_Press(float x, float y, float angle, enum TrackKind kind)
{
	const uint16 packed = Tile_PackXY(clamp(0, (int)x / TILE_SIZE, MAP_SIZE_MAX - 1), clamp(0, (int)y / TILE_SIZE, MAP_SIZE_MAX - 1));

	/* What moves in the fog is not given away by its tracks. */
	if (!Tracks_IsSand(packed) || !Map_IsUnveiledToHouse(g_playerHouseID, packed) || g_mapVisible[packed].fogOverlayBits == 0xF)
		return;

	const int a = (int)lroundf(angle * NUM_ANGLES / ALLEGRO_PI);
	Mark *m = &s_marks[s_next];

	m->x = x;
	m->y = y;
	m->angle = (uint8)(((a % NUM_ANGLES) + NUM_ANGLES) % NUM_ANGLES);
	m->kind = (uint8)kind;
	m->made = g_timerGame;

	/* Each rut by itself: they are not over the same sand. */
	{
		const float b = ALLEGRO_PI * m->angle / NUM_ANGLES;
		const float ox = -sinf(b) * s_kind[kind].gauge, oy = cosf(b) * s_kind[kind].gauge;

		m->deep[0] = Tracks_Depth(x - ox, y - oy);
		m->deep[1] = Tracks_Depth(x + ox, y + oy);
	}

	s_next = (s_next + 1) % MAX_MARKS;
	if (s_num < MAX_MARKS)
		s_num++;
}

static void
Tracks_Follow(const Unit *u, enum TrackKind kind)
{
	Driver *d = &s_driver[u->o.index];
	const float x = u->o.position.x / 16.0f, y = u->o.position.y / 16.0f;
	float dx = x - d->x, dy = y - d->y;
	float dist = sqrtf(dx * dx + dy * dy);

	/* A new one, or set down somewhere else by a carryall. */
	if (!d->known || d->type != u->o.type || dist > 3 * TILE_SIZE) {
		*d = (Driver){ .known = true, .type = u->o.type, .x = x, .y = y };
		return;
	}

	while (dist >= SPACING) {
		const float to = atan2f(dy, dx);

		d->x += dx * SPACING / dist;
		d->y += dy * SPACING / dist;

		/* It comes round over a few marks, not on the spot. */
		if (d->turned) {
			const float turn = remainderf(to - d->angle, 2.0f * ALLEGRO_PI);

			d->angle += (fabsf(turn) > 2.4f) ? turn : clamp(-0.35f, turn, 0.35f);
		} else {
			d->angle = to;
			d->turned = true;
		}

		Tracks_Press(d->x, d->y, d->angle, kind);

		dx = x - d->x;
		dy = y - d->y;
		dist = sqrtf(dx * dx + dy * dy);
	}
}

static float
Tracks_Left(int64_t age, int stay, int gone)
{
	const float t = clamp(0.0f, (float)(age - stay) / (gone - stay), 1.0f);

	return 1.0f - t * t * (3.0f - 2.0f * t);
}

/* Press the dunes down round the marks: soft patches of the flattened sand. */
static void
Tracks_Flatten(float left, float top, float basex, float basey, float width, float height)
{
	enum { SIDES = 8, BATCH = 128 };
	static ALLEGRO_VERTEX v[BATCH * SIDES * 3];
	ALLEGRO_BITMAP *sand = Terrain_GetPressed();
	int num = 0;

	if (sand == NULL)
		return;

	for (int i = 0; i < s_num; i++) {
		const Mark *m = &s_marks[(s_next - s_num + i + MAX_MARKS) % MAX_MARKS];
		const float r = s_kind[m->kind].gauge + 5.0f;
		const float cx = m->x, cy = m->y + 0.5f * LOWER;

		if (g_timerGame - m->made >= RUT_GONE || cx + r < left || cy + r < top || cx - r > left + width || cy - r > top + height)
			continue;

		/* Neighbours lie over each other: together nearly nine tenths. */
		const float a = 0.62f * (0.75f + 0.25f * m->deep[0]) * Tracks_Left(g_timerGame - m->made, RUT_STAY, RUT_GONE);
		const ALLEGRO_COLOR on = al_map_rgba_f(a, a, a, a), off = al_map_rgba_f(0.0f, 0.0f, 0.0f, 0.0f);

		for (int k = 0; k < SIDES; k++) {
			for (int c = 0; c < 3; c++, num++) {
				const float t = 2.0f * ALLEGRO_PI * (k + c - 1) / SIDES;
				const float x = (c == 0) ? cx : cx + r * cosf(t), y = (c == 0) ? cy : cy + r * sinf(t);

				v[num] = (ALLEGRO_VERTEX){
					.x = basex + x - left, .y = basey + y - top, .z = 0.0f,
					.u = TERRAIN_PRESSED_DETAIL * x, .v = TERRAIN_PRESSED_DETAIL * y,
					.color = (c == 0) ? on : off
				};
			}
		}

		if (num == BATCH * SIDES * 3) {
			al_draw_prim(v, NULL, sand, 0, num, ALLEGRO_PRIM_TRIANGLE_LIST);
			num = 0;
		}
	}

	if (num > 0)
		al_draw_prim(v, NULL, sand, 0, num, ALLEGRO_PRIM_TRIANGLE_LIST);
}

void
Tracks_Draw(void)
{
	PoolFindStruct find;

	/* Another mission, or a game loaded. */
	if (s_scenarioStart != g_tickScenarioStart || g_timerGame < s_lastTime) {
		s_scenarioStart = g_tickScenarioStart;
		s_num = s_next = 0;
		memset(s_driver, 0, sizeof(s_driver));
	}
	s_lastTime = g_timerGame;

	if (!g_detailed_terrain || !Tracks_MakeAtlas())
		return;

	for (const Unit *u = Unit_FindFirst(&find, HOUSE_INVALID, UNIT_INVALID); u != NULL; u = Unit_FindNext(&find)) {
		const int kind = Tracks_KindOf(u);

		if (kind >= 0 && u->o.index < UNIT_INDEX_MAX_RAISED)
			Tracks_Follow(u, (enum TrackKind)kind);
	}

	if (s_num == 0)
		return;

	const WidgetInfo *wi = &g_table_gameWidgetInfo[GAME_WIDGET_VIEWPORT];
	const float left = (float)TILE_SIZE * Tile_GetPackedX(g_viewportPosition) + g_viewport_scrollOffsetX;
	const float top = (float)TILE_SIZE * Tile_GetPackedY(g_viewportPosition) + g_viewport_scrollOffsetY;
	const float basex = g_widgetProperties[WINDOWID_VIEWPORT].xBase, basey = g_widgetProperties[WINDOWID_VIEWPORT].yBase;
	const int size = CELL * DETAIL;
	int op, src, dst;

	al_get_blender(&op, &src, &dst);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_INVERSE_ALPHA);
	Tracks_Flatten(left, top, basex, basey, wi->width, wi->height);
	al_hold_bitmap_drawing(true);

	for (int i = 0; i < s_num; i++) {
		const Mark *m = &s_marks[(s_next - s_num + i + MAX_MARKS) % MAX_MARKS];
		const int64_t age = g_timerGame - m->made;

		if (age >= RUT_GONE)
			continue;

		const float x = m->x - left, y = m->y - top;

		if (x < -CELL / 2 || y < -CELL / 2 || x > wi->width + CELL / 2 || y > wi->height + CELL / 2)
			continue;

		/* Built over, or blown up. */
		if (!Tracks_IsSand(Tile_PackXY((int)m->x / TILE_SIZE, (int)m->y / TILE_SIZE)))
			continue;

		const float rut = Tracks_Left(age, RUT_STAY, RUT_GONE), tread = Tracks_Left(age, TREAD_STAY, TREAD_GONE);

		for (int k = 0; k < 4; k++) {
			const float a = m->deep[k & 1] * rut * (k < 2 ? tread : 1.0f - tread);

			if (a > 0.01f) {
				al_draw_tinted_scaled_bitmap(s_atlas, al_map_rgba_f(a, a, a, a), size * m->angle, size * (4 * m->kind + k), size, size,
						basex + x - CELL / 2, basey + y + LOWER - CELL / 2, CELL, CELL, 0);
			}
		}
	}

	al_hold_bitmap_drawing(false);
	al_set_blender(op, src, dst);
}
