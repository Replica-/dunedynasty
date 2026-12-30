/* common_a5.c */

#include <assert.h>
#include <allegro5/allegro.h>
#include <math.h>
#include "errorlog.h"
#include "os/math.h"

#include "common_a5.h"

#include "audio/audio_a5.h"
#include "config.h"
#include "input/input_a5.h"
#include "input/mouse.h"
#include "timer/timer_a5.h"
#include "msglog.h"
#include "video/video_a5.h"

ALLEGRO_EVENT_QUEUE *g_a5_input_queue;
bool g_headless = false;

static ALLEGRO_BITMAP *s_transform[SCREENDIV_MAX];
static enum ScreenDivID curr_transform;

/*--------------------------------------------------------------*/

static void
A5_InitScreenDiv(ALLEGRO_BITMAP *parent, enum ScreenDivID divID,
		float x1, float y1, float x2, float y2)
{
	ScreenDiv *div = &g_screenDiv[divID];
	ALLEGRO_TRANSFORM trans;

	if (g_aspect_correction == ASPECT_RATIO_CORRECTION_FULL) {
		div->scaley = div->scalex * GFX_AspectCorrection_GetRatio();
	} else {
		div->scaley = div->scalex;
	}

	if (divID == SCREENDIV_MENUBAR) {
		y2 = div->scaley * y2;
	}

	const float w = x2 - x1;
	const float h = y2 - y1;

	div->x = x1;
	div->y = y1;
	div->width = ceil(w / div->scalex);
	div->height = ceil(h / div->scaley - 0.001f);

	al_destroy_bitmap(s_transform[divID]);
	s_transform[divID] = al_create_sub_bitmap(parent, x1, y1 + GFX_ScreenShake_Offset(), w, h);
	al_set_target_bitmap(s_transform[divID]);

	if (divID == SCREENDIV_MAIN) {
		al_identity_transform(&trans);
		al_use_transform(&trans);
	} else {
		al_build_transform(&trans, 0, 0, div->scalex, div->scaley, 0.0f);
		al_use_transform(&trans);
	}
}

static bool s_menuAlignLeft;

/* Put the menu screen at the left of a widescreen window, instead of in the
 * middle, as the mentat screens are (they fill the right with a wall).
 */
void
A5_SetMenuAlignLeft(bool left)
{
	if (left == s_menuAlignLeft)
		return;

	s_menuAlignLeft = left;
	A5_InitTransform(false);
}

static bool s_menuCompact;

/* Draw the menu screen at a bit over half its size, in the middle of the window,
 * for the in-game options.
 */
void
A5_SetMenuCompact(bool compact)
{
	if (compact == s_menuCompact)
		return;

	s_menuCompact = compact;
	A5_InitTransform(false);
}

void
A5_InitTransform(bool screen_size_changed)
{
	ALLEGRO_TRANSFORM trans;

	const float pixel_aspect_ratio = GFX_AspectCorrection_GetRatio();

	/* Identity. */
	if (screen_size_changed) {
		s_transform[SCREENDIV_MAIN] = al_get_target_bitmap();
		assert(!al_is_sub_bitmap(s_transform[SCREENDIV_MAIN]));

		al_identity_transform(&trans);
		al_use_transform(&trans);
	}

	const double preferred_aspect = (double)SCREEN_WIDTH / SCREEN_HEIGHT;
	const double aspect = pixel_aspect_ratio * TRUE_DISPLAY_WIDTH / TRUE_DISPLAY_HEIGHT;

	float scale = (double)TRUE_DISPLAY_WIDTH / SCREEN_WIDTH;
	float offx = 0.0f;
	float offy = 0.0f;

	/* Tall screens. */
	if (aspect < preferred_aspect - 0.001) {
		const double newh = pixel_aspect_ratio * scale * SCREEN_HEIGHT;
		offy = (TRUE_DISPLAY_HEIGHT - newh) / 2;
	} else if (aspect > preferred_aspect + 0.001) {
		scale = (double)TRUE_DISPLAY_HEIGHT / (pixel_aspect_ratio * SCREEN_HEIGHT);
		const double neww = scale * SCREEN_WIDTH;
		offx = s_menuAlignLeft ? 0.0f : (TRUE_DISPLAY_WIDTH - neww) / 2;
	}

	ALLEGRO_BITMAP *target = s_transform[SCREENDIV_MAIN];
	assert(target != NULL);

	/* Menu. */
	{
		ScreenDiv *div = &g_screenDiv[SCREENDIV_MENU];
		float menu_scale = scale;

		if (s_menuCompact) {
			menu_scale = min(scale, 1.2f * max(2.0f, floorf(scale / 2 + 0.5f)));
			offx = (TRUE_DISPLAY_WIDTH - menu_scale * SCREEN_WIDTH) / 2;
			offy = (TRUE_DISPLAY_HEIGHT - menu_scale * pixel_aspect_ratio * SCREEN_HEIGHT) / 2;
		}

		div->x = offx;
		div->y = offy;
		div->scalex = menu_scale;
		div->scaley = menu_scale * pixel_aspect_ratio;

		ALLEGRO_BITMAP *sub = al_create_sub_bitmap(target, 0, 0, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);
		al_set_target_bitmap(sub);

		al_destroy_bitmap(s_transform[SCREENDIV_MENU]);
		s_transform[SCREENDIV_MENU] = sub;
		al_build_transform(&trans, offx, offy, div->scalex, div->scaley, 0.0f);
		al_use_transform(&trans);
	}

	/* Hud. */
	{
		ScreenDiv *div = &g_screenDiv[SCREENDIV_HUD];
		div->scalex = scale / 2;
		div->scaley = (scale / 2) * pixel_aspect_ratio;
		div->width  = TRUE_DISPLAY_WIDTH / div->scalex;
		div->height = TRUE_DISPLAY_HEIGHT / div->scaley;
		div->x = 0;
		div->y = 0;

		ALLEGRO_BITMAP *sub = al_create_sub_bitmap(target, 0, 0, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);
		al_set_target_bitmap(sub);

		al_destroy_bitmap(s_transform[SCREENDIV_HUD]);
		s_transform[SCREENDIV_HUD] = sub;
		al_build_transform(&trans, 0, 0, div->scalex, div->scaley, 0.0f);
		al_use_transform(&trans);
	}

	ScreenDiv *menubar = &g_screenDiv[SCREENDIV_MENUBAR];
	A5_InitScreenDiv(target, SCREENDIV_MENUBAR,
			0.0f, 0.0f, TRUE_DISPLAY_WIDTH, MsgLog_MenubarHeight());

	ScreenDiv *sidebar = &g_screenDiv[SCREENDIV_SIDEBAR];
	A5_InitScreenDiv(target, SCREENDIV_SIDEBAR,
			TRUE_DISPLAY_WIDTH - sidebar->scalex * SIDEBAR_WIDTH, menubar->scaley * menubar->height,
			TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);

	A5_InitScreenDiv(target, SCREENDIV_VIEWPORT,
			0.0f, menubar->scaley * menubar->height, sidebar->x, TRUE_DISPLAY_HEIGHT);

	A5_UseTransform(curr_transform);
}

bool
A5_InitSystem(void)
{
	if (!al_init()) {
		Error("al_init() failed.\n");
		return false;
	}

#ifdef ALLEGRO_WINDOWS
	al_set_app_name("Dune Dynasty");
#else
	al_set_app_name("dunedynasty");
#endif

	ConfigA5_InitDataDirectoriesAndLoadConfigFile();

	return true;
}

bool
A5_Init(void)
{
	GameOptions_Load();

	g_a5_input_queue = al_create_event_queue();
	if (g_a5_input_queue == NULL) {
		Error("g_a5_input_queue = al_create_event_queue() failed.\n");
		return false;
	}

	if (!InputA5_Init())
		return false;

	if (!VideoA5_Init())
		return false;

	if (!TimerA5_Init())
		return false;

	AudioA5_Init();
	A5_InitTransform(true);

	return true;
}

void
A5_Uninit(void)
{
	GameOptions_Save();

	al_set_target_bitmap(s_transform[SCREENDIV_MAIN]);

	s_transform[SCREENDIV_MAIN] = NULL;

	for (enum ScreenDivID div = SCREENDIV_MAIN + 1; div < SCREENDIV_MAX; div++) {
		al_destroy_bitmap(s_transform[div]);
		s_transform[div] = NULL;
	}

	AudioA5_Uninit();
	TimerA5_Uninit();
	VideoA5_Uninit();
	InputA5_Uninit();

	al_destroy_event_queue(g_a5_input_queue);
	g_a5_input_queue = NULL;
}

void
A5_UseTransform(enum ScreenDivID div)
{
	al_set_target_bitmap(s_transform[div]);
	curr_transform = div;

	/* The whole window, always in its own pixels.  The in-game options used to leave their
	 * offset and scale behind here, and the clock was then drawn outside the window.
	 */
	if (div == SCREENDIV_MAIN) {
		ALLEGRO_TRANSFORM identity;

		al_identity_transform(&identity);
		al_use_transform(&identity);
	}
}

enum ScreenDivID
A5_SaveTransform(void)
{
	return curr_transform;
}
