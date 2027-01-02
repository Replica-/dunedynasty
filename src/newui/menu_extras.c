/* menu_extras.c
 *
 * The options and the extras: a row of tabs with a panel below it, over the
 * dunes of the title screen.
 */

#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <allegro5/allegro.h>
#include "enum_string.h"
#include "../os/common.h"
#include "../os/math.h"
#include "../os/strings.h"

#include "menu.h"

#include "mentat.h"
#include "scrollbar.h"
#include "../enhancement.h"
#include "../audio/audio.h"
#include "../config.h"
#include "../cutscene.h"
#include "../gui/font.h"
#include "../gui/gui.h"
#include "../gui/mentat.h"
#include "../gui/widget.h"
#include "../input/input.h"
#include "../input/mouse.h"
#include "../mods/skirmish.h"
#include "../autosave.h"
#include "../opendune.h"
#include "../scenario.h"
#include "../shape.h"
#include "../string.h"
#include "../structure.h"
#include "../unit.h"
#include "../timer/timer.h"
#include "../video/conquest_a5.h"
#include "../video/hdr_a5.h"
#include "../video/video.h"
#include "../video/video_a5.h"
#include "../wsa.h"

enum ExtrasMenu {
	EXTRASMENU_VIDEO_OPTIONS,
	EXTRASMENU_MUSIC_OPTIONS,
	EXTRASMENU_GAMEPLAY_OPTIONS,
	EXTRASMENU_CUTSCENES,
	EXTRASMENU_GALLERY,
	EXTRASMENU_JUKEBOX,
	EXTRASMENU_HISCORES,

	EXTRASMENU_MAX
};

enum {
	WIDGET_BACK = 1,
	WIDGET_LIST = 3,
	WIDGET_SCROLLBAR = 15,
	WIDGET_SCROLL_DOWN = 16,
	WIDGET_SCROLL_UP = 17,
	WIDGET_TAB = 20,

	PANEL_X1 = 6,
	PANEL_Y1 = 26,
	PANEL_X2 = 314,
	PANEL_Y2 = 181,

	TAB_W = 43,
	TAB_PITCH = 44,
	TAB_Y = 11,

	COLUMN_W = 140,
	COLUMN_LEFT = 14,
	COLUMN_RIGHT = 166,
	CONTENT_Y = 33,

	LIST_Y = 34,
	LIST_ROWS = 14,
	LIST_ROW_H = 10,

	CHIP_H = 11,
	CHIP_GAP = 3
};

/* Colours of the palette. */
enum {
	COLOUR_BRIGHT = 16,
	COLOUR_TEXT = 18,
	COLOUR_DIM = 22,
	COLOUR_TITLE = 216
};

enum OptionType {
	OPTION_TITLE,       /* Above a group; the note is at the right of it. */
	OPTION_CHOICE,      /* A button; one of those with the same setting is on. */
	OPTION_CHECK,       /* On or off, with a note below it.  Grey without a setting. */
	OPTION_ACTION       /* A button that does something. */
};

typedef struct Option {
	enum OptionType type;
	float x, y, w, h;
	char text[64];
	char note[64];
	int *setting;
	int value;
	bool *check;
} Option;

static Widget *extras_widgets;
static enum ExtrasMenu extras_page;

static Option s_option[96];
static int s_numOptions;
static int s_focus = -1;            /* The option under the mouse, or chosen with the keys. */
static int s_lastMouseX, s_lastMouseY;

/* Where the next option goes. */
static float s_columnX, s_columnW, s_penX, s_penY;

static struct DisplayMode *s_resolution;     /* Smallest first; without a width if it is a double. */
static int s_numResolutions;
static int s_currentResolution;
static int s_resolutionPage;

static int s_cutscene;

/* The subject that is shown in the gallery. */
static const ScrollbarItem *s_subject;
static char s_subjectText[4][64];
static int s_subjectCost;

/*--------------------------------------------------------------*/

static float
Extras_TextWidth(const char *str, float scale)
{
	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x22);
	return scale * Font_GetStringWidth(str);
}

/* align: 0 for left, 0.5 for the middle, 1 for right. */
static void
Extras_DrawText(const char *str, float x, float y, uint8 colour, float scale, float align)
{
	const ALLEGRO_TRANSFORM old = *al_get_current_transform();
	ALLEGRO_TRANSFORM trans;

	x -= align * Extras_TextWidth(str, scale);
	al_build_transform(&trans, x, y, scale, scale, 0.0f);
	al_compose_transform(&trans, &old);
	al_use_transform(&trans);
	GUI_DrawText_Wrapper("%s", 0, 0, colour, 0, 0x22, str);
	al_use_transform(&old);
}

/* As above, but smaller if it is too wide. */
static void
Extras_DrawTextFit(const char *str, float x, float y, uint8 colour, float scale, float align, float width)
{
	const float w = Extras_TextWidth(str, scale);

	if (w > width) {
		y += 4.0f * scale * (1.0f - width / w);
		scale *= width / w;
	}

	Extras_DrawText(str, x, y, colour, scale, align);
}

static void
Extras_DrawChip(float x, float y, float w, float h, bool on, bool lit)
{
	if (on) {
		Prim_FillRect_RGBA(x, y, x + w, y + h, 156, 58, 16, 225);
		Prim_FillRect_RGBA(x, y, x + w, y + 0.45f * h, 255, 190, 100, 38);
	} else {
		Prim_FillRect_RGBA(x, y, x + w, y + h, lit ? 92 : 44, lit ? 48 : 24, lit ? 18 : 12, 210);
	}

	if (on || lit)
		Prim_Rect_RGBA(x, y, x + w, y + h, 255, 214, 124, 255, 0.55f);
	else
		Prim_Rect_RGBA(x, y, x + w, y + h, 138, 92, 34, 255, 0.45f);
}

/*--------------------------------------------------------------*/

static Option *
Extras_AddOption(enum OptionType type, const char *text)
{
	assert(s_numOptions < (int)lengthof(s_option));

	Option *o = &s_option[(s_numOptions < (int)lengthof(s_option)) ? s_numOptions++ : s_numOptions - 1];

	memset(o, 0, sizeof(*o));
	o->type = type;
	snprintf(o->text, sizeof(o->text), "%s", text);
	return o;
}

static void
Extras_StartColumn(float x, float w)
{
	s_columnX = s_penX = x;
	s_columnW = w;
	s_penY = CONTENT_Y;
}

/* Below the buttons that may be on this row. */
static void
Extras_NextRow(void)
{
	if (s_penX > s_columnX) {
		s_penX = s_columnX;
		s_penY += CHIP_H + CHIP_GAP;
	}
}

static void
Extras_AddTitle(const char *text, const char *note)
{
	Extras_NextRow();
	if (s_penY > CONTENT_Y)
		s_penY += 5;

	Option *o = Extras_AddOption(OPTION_TITLE, text);

	snprintf(o->note, sizeof(o->note), "%s", note);
	o->x = s_columnX;
	o->y = s_penY;
	o->w = s_columnW;
	s_penY += 12;
}

/* A button behind the last one, or on the next row if it does not fit.
 * w: how wide it is, or 0 for as wide as its text.
 */
static Option *
Extras_AddChip(enum OptionType type, const char *text, float w)
{
	Option *o = Extras_AddOption(type, text);

	if (w <= 0.0f)
		w = Extras_TextWidth(text, 0.75f) + 7.0f;

	if (s_penX + w > s_columnX + s_columnW + 0.1f)
		Extras_NextRow();

	o->x = s_penX;
	o->y = s_penY;
	o->w = w;
	o->h = CHIP_H;
	s_penX += w + CHIP_GAP;
	return o;
}

static void
Extras_AddChoice(const char *text, float w, int *setting, int value)
{
	Option *o = Extras_AddChip(OPTION_CHOICE, text, w);

	o->setting = setting;
	o->value = value;
}

static void
Extras_AddAction(const char *text, float w, int value)
{
	Extras_AddChip(OPTION_ACTION, text, w)->value = value;
}

static void
Extras_AddCheck(const char *text, const char *note, bool *check)
{
	Extras_NextRow();

	Option *o = Extras_AddOption(OPTION_CHECK, text);

	snprintf(o->note, sizeof(o->note), "%s", note);
	o->check = check;
	o->x = s_columnX;
	o->y = s_penY;
	o->w = s_columnW;
	o->h = (note[0] != '\0') ? 20 : 11;
	s_penY += o->h + ((note[0] != '\0') ? 4 : 1);
}

static bool
Extras_CanFocus(const Option *o)
{
	return o->type == OPTION_CHOICE || o->type == OPTION_ACTION || (o->type == OPTION_CHECK && o->check != NULL);
}

static void
Extras_DrawOption(const Option *o, bool lit)
{
	switch (o->type) {
		case OPTION_TITLE:
			Extras_DrawText(o->text, o->x, o->y, COLOUR_TITLE, 5.0f / 6.0f, 0.0f);
			if (o->note[0] != '\0')
				Extras_DrawText(o->note, o->x + o->w, o->y + 1.2f, COLOUR_DIM, 0.6f, 1.0f);
			Prim_FillRect_RGBA(o->x, o->y + 8.6f, o->x + o->w, o->y + 9.0f, 150, 98, 30, 200);
			break;

		case OPTION_CHOICE:
		case OPTION_ACTION:
			{
				const bool on = (o->type == OPTION_CHOICE && *o->setting == o->value);

				Extras_DrawChip(o->x, o->y, o->w, o->h, on, lit);
				Extras_DrawTextFit(o->text, o->x + o->w / 2, o->y + 2.7f, (on || lit) ? COLOUR_BRIGHT : COLOUR_TEXT, 0.75f, 0.5f, o->w - 4.0f);
			}
			break;

		case OPTION_CHECK:
			{
				const float bx = o->x + 1.0f, by = o->y + 1.2f;
				const bool on = (o->check != NULL && *o->check);

				if (lit)
					Prim_FillRect_RGBA(o->x - 3.0f, o->y - 1.5f, o->x + o->w, o->y + o->h - 0.5f, 168, 60, 16, 90);

				if (o->check != NULL)
					Extras_DrawChip(bx, by, 7.8f, 6.5f, false, lit);
				if (on) {
					Prim_FillRect_RGBA(bx + 1.7f, by + 1.4f, bx + 6.1f, by + 5.1f, 214, 120, 34, 255);
					Prim_FillRect_RGBA(bx + 1.7f, by + 1.4f, bx + 6.1f, by + 2.8f, 255, 214, 124, 255);
				}

				Extras_DrawTextFit(o->text, o->x + 13.0f, o->y + 1.0f, (o->check == NULL) ? COLOUR_DIM : (on || lit) ? COLOUR_BRIGHT : COLOUR_TEXT, 0.8f, 0.0f, o->w - 14.0f);
				if (o->note[0] != '\0')
					Extras_DrawTextFit(o->note, o->x + 13.0f, o->y + 10.0f, COLOUR_DIM, 0.64f, 0.0f, o->w - 14.0f);
			}
			break;
	}
}

static int
Extras_OptionAt(int x, int y)
{
	for (int i = 0; i < s_numOptions; i++) {
		const Option *o = &s_option[i];

		if (Extras_CanFocus(o) && o->x <= x && x < o->x + o->w && o->y <= y && y < o->y + o->h)
			return i;
	}

	return -1;
}

/* With the arrow keys: to the nearest option in that direction. */
static void
Extras_MoveFocus(int dx, int dy)
{
	int best = -1;
	float bestDist = 0.0f;

	for (int i = 0; i < s_numOptions; i++) {
		const Option *o = &s_option[i];
		float dist = i;

		if (!Extras_CanFocus(o))
			continue;

		if (s_focus >= 0) {
			const Option *f = &s_option[s_focus];
			const float ox = o->x + min(o->w, 30.0f) / 2, oy = o->y + min(o->h, 11.0f) / 2;
			const float fx = f->x + min(f->w, 30.0f) / 2, fy = f->y + min(f->h, 11.0f) / 2;
			const float along = (ox - fx) * dx + (oy - fy) * dy;
			const float aside = fabsf((ox - fx) * dy) + fabsf((oy - fy) * dx);

			if (along < 2.0f)
				continue;

			dist = along + 3.0f * aside;
		}

		if (best < 0 || dist < bestDist) {
			best = i;
			bestDist = dist;
		}
	}

	if (best >= 0)
		s_focus = best;
}

/*--------------------------------------------------------------*/

/* Go on to the next subject from the name of a category. */
static void
Extras_SkipCategory(Widget *w, bool up)
{
	const ScrollbarItem *si = Scrollbar_GetSelectedItem(w);

	if (si == NULL || si->type != SCROLLBAR_CATEGORY || ((WidgetScrollbar *)w->data)->scrollMax < 2)
		return;

	if (up && si != Scrollbar_GetItem(w, 0))
		Scrollbar_CycleUp(w);
	else
		Scrollbar_CycleDown(w);
}

/* The list of the gallery and the jukebox. */
static void
Extras_ShowList(int x, int w)
{
	Widget *list = GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST);
	Widget *bar = GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_SCROLLBAR);
	WidgetScrollbar *ws = bar->data;

	list->offsetX = x;
	list->offsetY = LIST_Y;
	list->width = w;
	list->height = LIST_ROWS * LIST_ROW_H;
	bar->offsetX = x + w + 2;
	bar->offsetY = LIST_Y;
	bar->width = 6;
	bar->height = LIST_ROWS * LIST_ROW_H;
	ws->itemHeight = LIST_ROW_H;

	GUI_Widget_Scrollbar_Init(bar, ws->scrollMax, LIST_ROWS, 0);
	GUI_Widget_MakeVisible(list);
	GUI_Widget_MakeVisible(bar);

	Extras_SkipCategory(bar, false);
}

static void
Extras_HideList(void)
{
	GUI_Widget_MakeInvisible(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST));
	GUI_Widget_MakeInvisible(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_SCROLLBAR));
}

static void
Extras_DrawList(Widget *w)
{
	const WidgetScrollbar *ws = w->data;
	const ScrollbarItem *selected = Scrollbar_GetSelectedItem(w);

	for (int i = 0; i < ws->scrollPageSize; i++) {
		const ScrollbarItem *si = Scrollbar_GetItem(w, ws->scrollPosition + i);
		const float x = w->offsetX, y = w->offsetY + i * ws->itemHeight;

		if (si == NULL)
			break;

		if (si->type == SCROLLBAR_CATEGORY) {
			Extras_DrawTextFit(si->text, x + 2, y + 1.4f, COLOUR_TITLE, 0.8f, 0.0f, w->width - 4);
			continue;
		}

		if (si == selected) {
			Prim_FillRect_RGBA(x, y, x + w->width, y + ws->itemHeight - 0.5f, 168, 60, 16, 150);
			Prim_FillRect_RGBA(x, y, x + 1.2f, y + ws->itemHeight - 0.5f, 255, 206, 110, 255);
		} else if (x <= g_mouseX && g_mouseX < x + w->width && y <= g_mouseY && g_mouseY < y + ws->itemHeight) {
			Prim_FillRect_RGBA(x, y, x + w->width, y + ws->itemHeight - 0.5f, 168, 60, 16, 60);
		}

		Extras_DrawTextFit(si->text, x + 8, y + 1.6f, (si == selected) ? COLOUR_BRIGHT : COLOUR_TEXT, 0.75f, 0.0f, w->width - 10);
	}
}

static void
Extras_DrawScrollbar(Widget *w)
{
	const WidgetScrollbar *ws = w->data;
	const float x1 = w->offsetX + 0.8f, x2 = w->offsetX + w->width - 0.8f;
	const float y1 = w->offsetY;

	if (ws->scrollMax <= ws->scrollPageSize)
		return;

	Prim_FillRect_RGBA(x1, y1, x2, y1 + w->height, 0, 0, 0, 120);
	Prim_Rect_RGBA(x1, y1, x2, y1 + w->height, 110, 72, 26, 255, 0.4f);

	const float t = y1 + 1 + ws->position;
	const bool lit = (w->state.hover1 || ws->pressed);

	Prim_FillRect_RGBA(x1 + 0.7f, t, x2 - 0.7f, t + ws->size, lit ? 255 : 214, lit ? 206 : 154, lit ? 110 : 58, 255);
}

/*--------------------------------------------------------------*/

static bool Extras_ClickTab(Widget *w);

static void
Extras_DrawTab(Widget *w)
{
	static const char *text[EXTRASMENU_MAX] = {
		"Video", "Music", "Gameplay", "Cutscenes", "Gallery", "Jukebox", "Hiscores"
	};
	const enum ExtrasMenu page = w->index - WIDGET_TAB;
	const bool on = (page == extras_page);
	const bool lit = w->state.hover1;
	const float x1 = w->offsetX, x2 = x1 + w->width;
	const float y1 = w->offsetY + (on ? 0.0f : 2.0f), y2 = PANEL_Y1;

	if (on) {
		/* It opens into the panel: no line between them. */
		Prim_FillRect_RGBA(x1, y1, x2, y2 - 0.8f, 34, 16, 8, 235);
		Prim_FillRect_RGBA(x1, y2 - 0.8f, x2, y2 + 2.4f, 24, 12, 7, 255);
		Prim_FillRect_RGBA(x1, y1, x2, y1 + 1.6f, 255, 206, 110, 255);
	} else {
		Prim_FillRect_RGBA(x1, y1, x2, y2 - 0.8f, lit ? 84 : 20, lit ? 40 : 10, lit ? 14 : 7, 205);
		Prim_FillRect_RGBA(x1, y1, x2, y1 + 0.7f, 150, 98, 30, 255);
	}

	const int light = on ? 255 : 150;
	const int g = on ? 206 : 98, b = on ? 110 : 30;

	Prim_FillRect_RGBA(x1, y1, x1 + 0.6f, y2 - 0.4f, light, g, b, 255);
	Prim_FillRect_RGBA(x2 - 0.6f, y1, x2, y2 - 0.4f, light, g, b, 255);

	Extras_DrawTextFit(text[page], (x1 + x2) / 2, y1 + (on ? 4.6f : 3.6f), (on || lit) ? COLOUR_BRIGHT : COLOUR_TEXT,
			5.0f / 6.0f, 0.5f, w->width - 4.0f);
}

static void
Extras_DrawBack(Widget *w)
{
	Extras_DrawChip(w->offsetX, w->offsetY, w->width, w->height, false, w->state.hover1);
	Extras_DrawText("Back", w->offsetX + w->width / 2.0f, w->offsetY + 2.6f, w->state.hover1 ? COLOUR_BRIGHT : COLOUR_TEXT, 5.0f / 6.0f, 0.5f);
}

static void
Extras_SetDrawProc(Widget *w, void (*proc)(Widget *w))
{
	w->drawModeNormal = DRAW_MODE_CUSTOM_PROC;
	w->drawModeSelected = DRAW_MODE_CUSTOM_PROC;
	w->drawModeDown = DRAW_MODE_CUSTOM_PROC;
	w->drawParameterNormal.proc = proc;
	w->drawParameterSelected.proc = proc;
	w->drawParameterDown.proc = proc;
}

void
Extras_InitWidgets(void)
{
	Widget *w;

	w = GUI_Widget_Allocate(WIDGET_BACK, SCANCODE_ESCAPE, PANEL_X1, 185, SHAPE_INVALID, STR_NULL);
	w->shortcut = SCANCODE_ESCAPE;
	w->shortcut2 = SCANCODE_P;
	w->width = 44;
	w->height = 12;
	w->flags.buttonFilterLeft = 0x4;
	Extras_SetDrawProc(w, Extras_DrawBack);
	extras_widgets = GUI_Widget_Link(extras_widgets, w);

	for (int i = 0; i < EXTRASMENU_MAX; i++) {
		w = GUI_Widget_Allocate(WIDGET_TAB + i, SCANCODE_F1 + i, PANEL_X1 + TAB_PITCH * i, TAB_Y, SHAPE_INVALID, STR_NULL);
		w->width = TAB_W;
		w->height = PANEL_Y1 - TAB_Y;
		w->flags.buttonFilterLeft = 0x4;
		w->clickProc = Extras_ClickTab;
		Extras_SetDrawProc(w, Extras_DrawTab);
		extras_widgets = GUI_Widget_Link(extras_widgets, w);
	}

	/* The first window is the whole screen. */
	extras_widgets = Scrollbar_Allocate(extras_widgets, (enum WindowID)0, 0, 0, 0, false);
	Extras_SetDrawProc(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST), Extras_DrawList);
	Extras_SetDrawProc(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_SCROLLBAR), Extras_DrawScrollbar);
	/* Only a click selects, not the mouse just being there. */
	GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST)->flags.buttonFilterLeft = 0x1;
	GUI_Widget_MakeInvisible(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_SCROLL_DOWN));
	GUI_Widget_MakeInvisible(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_SCROLL_UP));
	Extras_HideList();
}

void
Extras_FreeWidgets(void)
{
	Menu_FreeWidgets(extras_widgets);
	free(s_resolution);
	s_resolution = NULL;
}

/*--------------------------------------------------------------*/

static int
VideoOptions_CompareModes(const void *a, const void *b)
{
	const struct DisplayMode *m = a, *n = b;

	return (m->width != n->width) ? (int)m->width - (int)n->width : (int)m->height - (int)n->height;
}

enum {
	ACTION_MORE_RESOLUTIONS = -1,
	CUTSCENE_CREDITS = 10
};

static void
VideoOptions_Initialise(void)
{
	static const char *windowText[] = { "Windowed", "Fullscreen", "Borderless" };
	static const char *aspectText[] = { "None", "Menus only", "Full", "Auto" };
	static const char *hdrText[HDR_MODE_MAX] = { "Off", "Normal", "Bright", "Brightest" };

	Extras_StartColumn(COLUMN_LEFT, COLUMN_W);

	Extras_AddTitle("Window", "after a restart");
	for (int i = WM_WINDOWED; i <= WM_FULLSCREEN_WINDOW; i++)
		Extras_AddChoice(windowText[i], 44.6f, (int *)&g_gameConfig.windowMode, i);

	Extras_AddTitle("Aspect ratio", "after a restart");
	for (int i = ASPECT_RATIO_CORRECTION_NONE; i <= ASPECT_RATIO_CORRECTION_AUTO; i++)
		Extras_AddChoice(aspectText[i], (i == ASPECT_RATIO_CORRECTION_PARTIAL) ? 45.0f : 28.6f, (int *)&g_aspect_correction, i);

	Extras_AddTitle("HDR", HdrA5_Available() ? "" : "display not in HDR mode");
	for (int i = HDR_OFF; i < HDR_MODE_MAX; i++)
		Extras_AddChoice(hdrText[i], 32.7f, &g_hdr_mode, i);

	Extras_AddTitle("Other", "");
	Extras_AddCheck("Hardware mouse cursor", "", &g_gameConfig.hardwareCursor);
	Extras_AddCheck("Old monitor look", "Scanlines and darker; after a restart", &g_gl_post_fx);

	/* The largest first.  Those that do not fit are on further pages. */
	enum { MAX_ON_PAGE = 27 };
	int num = 0, shown = 0;

	Extras_StartColumn(COLUMN_RIGHT, COLUMN_W);
	Extras_AddTitle("Resolution", "after a restart");

	for (int i = 0; i < s_numResolutions; i++)
		num += (s_resolution[i].width != 0) ? 1 : 0;

	const bool paged = (num > MAX_ON_PAGE);
	const int perPage = paged ? MAX_ON_PAGE - 1 : MAX_ON_PAGE;

	if (s_resolutionPage * perPage >= num)
		s_resolutionPage = 0;

	for (int i = s_numResolutions - 1; i >= 0; i--) {
		if (s_resolution[i].width == 0)
			continue;

		if (shown >= s_resolutionPage * perPage && shown < (s_resolutionPage + 1) * perPage) {
			char str[32];

			snprintf(str, sizeof(str), "%dx%d", s_resolution[i].width, s_resolution[i].height);
			Extras_AddChoice(str, 44.6f, &s_currentResolution, i);
		}

		shown++;
	}

	if (paged)
		Extras_AddAction("More...", 44.6f, ACTION_MORE_RESOLUTIONS);
}

static void
MusicOptions_Initialise(void)
{
	static const char *midiText[NUM_MIDI_FORMATS] = {
		"PC Speaker", "Tandy 3 voices", "General MIDI", "Roland MT-32"
	};
	enum { NOT_LISTED, AVAILABLE, UNAVAILABLE } state[NUM_MUSIC_SETS];

	/* These three are always there. */
	for (int i = 0; i < NUM_MUSIC_SETS; i++)
		state[i] = (i <= MUSICSET_FLUIDSYNTH) ? AVAILABLE : NOT_LISTED;

	/* The music of the main menu is in all sets, so it tells which are installed.  Some have more than one. */
	const MusicList *l = &g_table_music[MUSIC_MAIN_MENU];

	for (int i = 0; i < l->length - 1; i++) {
		const MusicInfo *m = &l->song[i];

		if (m->music_set < NUM_MUSIC_SETS && state[m->music_set] == NOT_LISTED)
			state[m->music_set] = (m->enable & MUSIC_FOUND) ? AVAILABLE : UNAVAILABLE;
	}

	Extras_StartColumn(COLUMN_LEFT, COLUMN_W);

	Extras_AddTitle("MIDI format", "after a restart");
	for (int i = MIDI_FORMAT_PCS; i < NUM_MIDI_FORMATS; i++)
		Extras_AddChoice(midiText[i], 68.0f, (int *)&g_midi_format, i);

	Extras_StartColumn(COLUMN_RIGHT, COLUMN_W);
	Extras_AddTitle("In battle", "");
	Extras_AddCheck("No attack music", "The calm music goes on during a fight", &g_disable_attack_music);

	/* All sets, in three columns; those that are not installed are grey. */
	const float top = CONTENT_Y + 12 + 2 * (CHIP_H + CHIP_GAP);
	int num = 0;

	Extras_StartColumn(COLUMN_LEFT, COLUMN_RIGHT + COLUMN_W - COLUMN_LEFT);
	s_penY = top;
	Extras_AddTitle("Music sets", "played at random; for the grey ones see the README");

	for (int pass = AVAILABLE; pass <= UNAVAILABLE; pass++) {
		for (int i = 0; i < NUM_MUSIC_SETS; i++) {
			if ((int)state[i] != pass)
				continue;

			Option *o = Extras_AddOption(OPTION_CHECK, g_table_music_set[i].name);

			o->check = (pass == AVAILABLE) ? &g_table_music_set[i].enable : NULL;
			o->x = COLUMN_LEFT + 98.0f * (num % 3);
			o->y = s_penY + 10.8f * (num / 3);
			o->w = 96.0f;
			o->h = 10.0f;
			num++;
		}
	}
}

static void
GameplayOptions_Initialise(void)
{
	Extras_StartColumn(COLUMN_LEFT, COLUMN_W);
	Extras_AddCheck("Auto save every 5 minutes", "Saves by itself while you play", &g_auto_save);
	Extras_AddCheck("Skip introduction video", "Starts at the main menu", &enhancement_skip_introduction);
	Extras_AddCheck("Fog of war", "Ground out of sight is hidden again", &enhancement_fog_of_war);
	Extras_AddCheck("Raise unit cap", "Original mode: up to 50 units each", &enhancement_raise_unit_cap);
	Extras_AddCheck("Raise structure cap", "100 more structures on the map", &enhancement_raise_structure_cap);
	Extras_AddCheck("Instant wall construction", "Walls take no time to build", &enhancement_instant_walls);

	Extras_StartColumn(COLUMN_RIGHT, COLUMN_W);
	Extras_AddCheck("Double light vehicle sight", "Trikes and quads see 4 tiles far", &enhancement_extend_sight_range);
	Extras_AddCheck("Extend spice sensor range", "Spice is found from further away", &enhancement_extend_spice_sensor);
	Extras_AddCheck("Unit control info in outpost", "Shows how many units you have", &enhancement_show_outpost_unit_info);
	Extras_AddCheck("Insatiable sandworms", "Original mode: worms never leave", &enhancement_insatiable_sandworms);
	Extras_AddCheck("True game speed adjustment", "Speed changes everything alike", &enhancement_true_game_speed_adjustment);
	Extras_AddCheck("Consistent directional damage", "Same damage from every side", &enhancement_attack_dir_consistency);
}

/*--------------------------------------------------------------*/

static void
PickCutscene_Initialise(void)
{
	static const struct {
		const char *name;
		int first, second, end;
	} house[3] = {
		{ "Harkonnen", HOUSEANIMATION_LEVEL4_HARKONNEN, HOUSEANIMATION_LEVEL8_HARKONNEN, HOUSEANIMATION_LEVEL9_HARKONNEN },
		{ "Atreides", HOUSEANIMATION_LEVEL4_ATREIDES, HOUSEANIMATION_LEVEL8_ATREIDES, HOUSEANIMATION_LEVEL9_ATREIDES },
		{ "Ordos", HOUSEANIMATION_LEVEL4_ORDOS, HOUSEANIMATION_LEVEL8_ORDOS, HOUSEANIMATION_LEVEL9_ORDOS }
	};
	const float w = PANEL_X2 - PANEL_X1 - 16.0f;
	const float third = (w - 2 * CHIP_GAP) / 3.0f;

	Extras_StartColumn(COLUMN_LEFT, w);
	Extras_AddTitle("Dune II", "");
	Extras_AddAction("Introduction", third, HOUSEANIMATION_INTRO);
	Extras_AddAction("Credits", third, CUTSCENE_CREDITS);

	for (int i = 0; i < 3; i++) {
		Extras_AddTitle(house[i].name, "");
		Extras_AddAction("Intermission 1", third, house[i].first);
		Extras_AddAction("Intermission 2", third, house[i].second);
		Extras_AddAction("End game", third, house[i].end);
	}
}

enum MenuAction
PlayCutscene_Loop(void)
{
	switch (s_cutscene) {
		case HOUSEANIMATION_INTRO:
			GameLoop_GameIntroAnimation();
			break;

		case CUTSCENE_CREDITS:
			GameLoop_GameCredits(HOUSE_INVALID);
			break;

		default:
			Cutscene_PlayAnimation(s_cutscene);
			break;
	}

	return MENU_EXTRAS;
}

static void
PickCampaign_Initialise(void)
{
	const float w = PANEL_X2 - PANEL_X1 - 16.0f;

	Extras_StartColumn(COLUMN_LEFT, w);
	Extras_AddTitle(String_Get_ByIndex(STR_HALL_OF_FAME), "choose a campaign");

	for (int i = 0; i < g_campaign_total; i++) {
		if (i == CAMPAIGNID_SKIRMISH || i == CAMPAIGNID_MULTIPLAYER || Campaign_IsSuperDune2(i))
			continue;

		Extras_AddAction((i == CAMPAIGNID_DUNE_II) ? "Dune II" : g_campaign_list[i].name, (w - 2 * CHIP_GAP) / 3.0f, i);
	}
}

/*--------------------------------------------------------------*/

static void
PickGallery_Initialise(void)
{
	Widget *list = GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST);

	/* Note: Use Harkonnen list which contains the Sardaukar and Frigate entries. */
	Mentat_LoadHelpSubjects(list, true, SEARCHDIR_GLOBAL_DATA_DIR, HOUSE_HARKONNEN, 9, true);
	Extras_ShowList(COLUMN_LEFT, 116);
}

/* The object of a picture, since it is not in the list. */
static const ObjectInfo *
PickGallery_WSAtoObject(const char *str)
{
	if (str == NULL || str[0] == '\0')
		return NULL;

	for (enum StructureType s = STRUCTURE_SLAB_1x1; s < STRUCTURE_MAX; s++) {
		const ObjectInfo *oi = &g_table_structureInfo_original[s].o;

		if ((oi->wsa != NULL) && (strcasecmp(str, oi->wsa) == 0))
			return oi;
	}

	for (enum UnitType u = UNIT_CARRYALL; u < UNIT_MAX; u++) {
		const ObjectInfo *oi = &g_table_unitInfo_original[u].o;

		if ((oi->wsa != NULL) && (strcasecmp(str, oi->wsa) == 0))
			return oi;
	}

	return NULL;
}

/* Show the subject that is selected in the list. */
static void
PickGallery_Update(MentatState *mentat)
{
	Widget *list = GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST);
	const ScrollbarItem *si = Scrollbar_GetSelectedItem(list);

	if (si == NULL || si->type != SCROLLBAR_ITEM || si == s_subject)
		return;

	s_subject = si;
	memset(s_subjectText, 0, sizeof(s_subjectText));
	GUI_Mentat_ShowHelp(list, SEARCHDIR_GLOBAL_DATA_DIR, HOUSE_HARKONNEN, 9);

	const ObjectInfo *oi = PickGallery_WSAtoObject(g_readBuffer);

	s_subjectCost = (oi != NULL) ? oi->buildCredits : 0;

	/* The name, and what is known of it, in lines. */
	const char *c = (mentat->desc != NULL) ? mentat->desc : si->text;

	for (int i = 0; i < (int)lengthof(s_subjectText) && *c != '\0'; i++) {
		size_t len = strcspn(c, "\r\n");

		snprintf(s_subjectText[i], sizeof(s_subjectText[i]), "%.*s", (int)len, c);
		c += len;
		c += strspn(c, "\r\n");
	}
}

static void
PickGallery_Draw(MentatState *mentat)
{
	const float x = 146.0f, y = LIST_Y, w = 160.0f, h = 96.0f;

	Prim_FillRect_RGBA(x - 0.8f, y - 0.7f, x + w + 0.8f, y + h + 0.7f, 150, 98, 30, 255);
	Prim_FillRect_RGBA(x, y, x + w, y + h, 0, 0, 0, 255);

	if (mentat->wsa != NULL && !Video_DrawHiresPreview(mentat->wsa_name, x, y, w, h)) {
		const int64_t curr_ticks = Timer_GetTicks();
		const int frame = mentat->wsa_frame + (curr_ticks - mentat->wsa_timer) / 7;

		if (!Video_DrawWSAWide(mentat->wsa, frame, 184, 112, x, y, w, h)) {
			Video_DrawWSAWide(mentat->wsa, 0, 184, 112, x, y, w, h);
			mentat->wsa_timer = curr_ticks;
			mentat->wsa_frame = 0;
		}
	}

	if (s_subjectCost > 0) {
		char str[32];

		snprintf(str, sizeof(str), "Cost %d", s_subjectCost);
		Extras_DrawText(str, x + w, y + h + 4.0f, COLOUR_BRIGHT, 0.8f, 1.0f);
	}

	for (int i = 0; i < (int)lengthof(s_subjectText); i++) {
		Extras_DrawTextFit(s_subjectText[i], x, y + h + ((i == 0) ? 4.0f : 6.5f + 9.0f * i), (i == 0) ? COLOUR_TITLE : COLOUR_TEXT,
				(i == 0) ? 0.85f : 0.72f, 0.0f, (i == 0 && s_subjectCost > 0) ? w - 48.0f : w);
	}
}

/*--------------------------------------------------------------*/

static void
PickMusic_Initialise(void)
{
	const struct {
		enum MusicID start, end;
		const char *name;
	} category[] = {
		{ MUSIC_IDLE1, MUSIC_BONUS, "Idle" },
		{ MUSIC_ATTACK1, MUSIC_ATTACK_OTHER, "Attack" },
		{ MUSIC_BRIEFING_HARKONNEN, MUSIC_END_GAME_ORDOS, "Mentat" },
		{ MUSIC_LOGOS, MUSIC_CREDITS, "Other" },
	};

	Widget *w = GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST);
	WidgetScrollbar *ws = w->data;
	ScrollbarItem *si;

	ws->scrollMax = 0;

	for (unsigned int c = 0; c < lengthof(category); c++) {
		bool lump_together = true;

		for (enum MusicID musicID = category[c].start; musicID <= category[c].end; musicID++) {
			if (g_table_music[musicID].count_found > 1) {
				lump_together = false;
				break;
			}
		}

		if (lump_together) {
			si = Scrollbar_AllocItem(w, SCROLLBAR_CATEGORY);
			snprintf(si->text, sizeof(si->text), "%s", category[c].name);
		}

		for (enum MusicID musicID = category[c].start; musicID <= category[c].end; musicID++) {
			const MusicList *l = &g_table_music[musicID];

			if (l->count_found == 0)
				continue;

			if (!lump_together) {
				si = Scrollbar_AllocItem(w, SCROLLBAR_CATEGORY);
				snprintf(si->text, sizeof(si->text), "%s", l->songname);
			}

			for (int s = 0; s < l->length; s++) {
				const MusicInfo *m = &l->song[s];

				if (!(m->enable & MUSIC_FOUND))
					continue;

				si = Scrollbar_AllocItem(w, SCROLLBAR_ITEM);
				si->d.offset = (s << 8) | musicID;

				if (m->songname != NULL) {
					snprintf(si->text, sizeof(si->text), "%s (%s)", m->songname, g_table_music_set[m->music_set].name);
				} else if (lump_together) {
					const char *sub = strchr(l->songname, ':');
					const char *str = (sub == NULL) ? l->songname : (sub + 2);

					snprintf(si->text, sizeof(si->text), "%s", str);
				} else {
					snprintf(si->text, sizeof(si->text), "%s", g_table_music_set[m->music_set].name);
				}
			}
		}
	}

	if (ws->scrollMax > 0)
		Extras_ShowList(COLUMN_LEFT, PANEL_X2 - PANEL_X1 - 26);
}

static void
PickMusic_Play(MentatState *mentat)
{
	const ScrollbarItem *si = Scrollbar_GetSelectedItem(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST));

	if (si == NULL || si->type == SCROLLBAR_CATEGORY)
		return;

	const enum MusicID musicID = (si->d.offset & 0xFF);
	const int s = (si->d.offset >> 8);

	mentat->desc_timer = Timer_GetTicks();
	Audio_PlayMusicFile(&g_table_music[musicID], &g_table_music[musicID].song[s]);
}

/* What is playing, at the bottom.  Too long a name scrolls. */
static void
PickMusic_DrawMessage(MentatState *mentat)
{
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_MENU];
	const float scale = 0.8f;
	const float x1 = 60.0f, x2 = PANEL_X2, y = 188.0f;
	const float width = Extras_TextWidth(music_message, scale);

	if (width <= x2 - x1) {
		Extras_DrawText(music_message, x2, y, COLOUR_TEXT, scale, 1.0f);
		return;
	}

	/* 2 second delay before scrolling. */
	float dx = -(float)(Timer_GetTicks() - mentat->desc_timer - 60 * 2) / 12;

	if (dx > 0.0f) {
		dx = 0.0f;
	} else if (dx + width + 32.0f <= 0.0f) {
		mentat->desc_timer = Timer_GetTicks() - 60 * 2;
		dx = 0.0f;
	}

	Video_SetClippingArea(div->scalex * x1 + div->x, div->scaley * (y - 2) + div->y, div->scalex * (x2 - x1), div->scaley * 12);
	Extras_DrawText(music_message, x1 + dx, y, COLOUR_TEXT, scale, 0.0f);
	Extras_DrawText(music_message, x1 + dx + width + 32.0f, y, COLOUR_TEXT, scale, 0.0f);
	Video_SetClippingArea(0, 0, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);
}

/*--------------------------------------------------------------*/

static void
Extras_OpenPage(enum ExtrasMenu page)
{
	extras_page = page;
	s_numOptions = 0;
	s_focus = -1;
	s_subject = NULL;
	g_mentat_state.wsa = NULL;
	Extras_HideList();

	switch (page) {
		case EXTRASMENU_VIDEO_OPTIONS:
			VideoOptions_Initialise();
			break;

		case EXTRASMENU_MUSIC_OPTIONS:
			MusicOptions_Initialise();
			break;

		case EXTRASMENU_GAMEPLAY_OPTIONS:
			GameplayOptions_Initialise();
			break;

		case EXTRASMENU_CUTSCENES:
			PickCutscene_Initialise();
			break;

		case EXTRASMENU_GALLERY:
			PickGallery_Initialise();
			break;

		case EXTRASMENU_JUKEBOX:
			if (g_enable_audio)
				PickMusic_Initialise();
			break;

		case EXTRASMENU_HISCORES:
			PickCampaign_Initialise();
			break;

		default:
			break;
	}
}

static bool
Extras_ClickTab(Widget *w)
{
	const enum ExtrasMenu page = w->index - WIDGET_TAB;

	if (page == extras_page)
		return false;

	Extras_OpenPage(page);
	return true;
}

void
Extras_Initialise(MentatState *mentat)
{
	mentat->desc_timer = Timer_GetTicks();
	g_playerHouseID = HOUSE_HARKONNEN;
	Menu_LoadPalette();

	if (s_resolution == NULL) {
		s_resolution = VideoA5_GetDisplayModes();
		s_numResolutions = (s_resolution != NULL) ? VideoA5_GetNumDisplayModes() : 0;
		qsort(s_resolution, s_numResolutions, sizeof(s_resolution[0]), VideoOptions_CompareModes);
	}

	s_currentResolution = -1;
	for (int i = 0; i < s_numResolutions; i++) {
		if (s_resolution[i].width != 0 && s_resolution[i].width == g_gameConfig.displayMode.width && s_resolution[i].height == g_gameConfig.displayMode.height)
			s_currentResolution = i;
	}

	s_lastMouseX = g_mouseX;
	s_lastMouseY = g_mouseY;
	Extras_OpenPage(extras_page);

	/* XXX: dodgy hack to clear the last selected widgets. */
	GUI_Widget_HandleEvents(main_menu_widgets);
}

void
Extras_Draw(MentatState *mentat)
{
	if (!ConquestA5_DrawModeBack())
		Prim_FillRect_i(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0);

	Menu_DrawGoldPanel(PANEL_X1, PANEL_Y1, PANEL_X2, PANEL_Y2, 215);

	for (int i = 0; i < s_numOptions; i++)
		Extras_DrawOption(&s_option[i], i == s_focus);

	if (extras_page == EXTRASMENU_GALLERY)
		PickGallery_Draw(mentat);
	else if (extras_page == EXTRASMENU_JUKEBOX && !g_enable_audio)
		Extras_DrawText("Music is off", (PANEL_X1 + PANEL_X2) / 2.0f, 98, COLOUR_TITLE, 1.0f, 0.5f);

	PickMusic_DrawMessage(mentat);

	GUI_DrawText_Wrapper(NULL, 0, 0, 15, 0, 0x11);
	GUI_Widget_DrawAll(extras_widgets);
}

static enum MenuAction
Extras_Activate(const Option *o)
{
	if (o->type == OPTION_CHECK) {
		*o->check = !*o->check;

		if (o->check == &g_gameConfig.hardwareCursor)
			Mouse_SwitchHWCursor();
	} else if (o->type == OPTION_CHOICE) {
		*o->setting = o->value;

		if (o->setting == &s_currentResolution) {
			g_gameConfig.displayMode.width = s_resolution[o->value].width;
			g_gameConfig.displayMode.height = s_resolution[o->value].height;
		}
	} else if (o->type == OPTION_ACTION) {
		switch (extras_page) {
			case EXTRASMENU_VIDEO_OPTIONS:
				s_resolutionPage++;
				Extras_OpenPage(extras_page);
				break;

			case EXTRASMENU_CUTSCENES:
				/* Fade in/out between playing cutscenes. */
				s_cutscene = o->value;
				return MENU_PLAY_CUTSCENE;

			case EXTRASMENU_HISCORES:
				MainMenu_SelectCampaign(o->value, 0);
				return MENU_HALL_OF_FAME;

			default:
				break;
		}
	}

	return MENU_EXTRAS;
}

static enum MenuAction
Extras_HandleKey(MentatState *mentat, int widgetID)
{
	const bool list = !GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_LIST)->flags.invisible;

	switch (widgetID) {
		case 0x8000 | WIDGET_BACK:
			return MENU_MAIN_MENU;

		case SCANCODE_TAB:
			Extras_OpenPage((extras_page + 1) % EXTRASMENU_MAX);
			return MENU_EXTRAS;

		case SCANCODE_MOUSE_LMB:
			{
				const int i = Extras_OptionAt(g_mouseX, g_mouseY);

				if (i >= 0) {
					s_focus = i;
					return Extras_Activate(&s_option[i]);
				}
			}
			return MENU_EXTRAS;

		case 0x8000 | WIDGET_LIST:
		case SCANCODE_ENTER:
		case SCANCODE_KEYPAD_5:
		case SCANCODE_SPACE:
			if (list)
				Extras_SkipCategory(GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_SCROLLBAR), false);
			if (list && extras_page == EXTRASMENU_JUKEBOX)
				PickMusic_Play(mentat);
			else if (!list && s_focus >= 0)
				return Extras_Activate(&s_option[s_focus]);
			return MENU_EXTRAS;

		default:
			break;
	}

	if (list) {
		Widget *w = GUI_Widget_Get_ByIndex(extras_widgets, WIDGET_SCROLLBAR);

		if ((widgetID & 0x8000) == 0)
			Scrollbar_HandleEvent(w, widgetID);

		Extras_SkipCategory(w, widgetID == SCANCODE_KEYPAD_8 || widgetID == SCANCODE_KEYPAD_9);
	} else {
		switch (widgetID) {
			case SCANCODE_KEYPAD_8: Extras_MoveFocus( 0, -1); break;
			case SCANCODE_KEYPAD_2: Extras_MoveFocus( 0,  1); break;
			case SCANCODE_KEYPAD_4: Extras_MoveFocus(-1,  0); break;
			case SCANCODE_KEYPAD_6: Extras_MoveFocus( 1,  0); break;
			default: break;
		}
	}

	return MENU_EXTRAS;
}

enum MenuAction
Extras_Loop(MentatState *mentat)
{
	static int64_t l_pause;

	const int64_t curr_ticks = Timer_GetTicks();
	const int widgetID = GUI_Widget_HandleEvents(extras_widgets);
	bool redraw = false;

	/* If we changed the extras menu page. */
	if (0x8000 + WIDGET_TAB <= widgetID && widgetID < 0x8000 + WIDGET_TAB + EXTRASMENU_MAX)
		return MENU_REDRAW | MENU_EXTRAS;

	/* The keys can choose an option too, until the mouse moves again. */
	if (g_mouseX != s_lastMouseX || g_mouseY != s_lastMouseY) {
		s_lastMouseX = g_mouseX;
		s_lastMouseY = g_mouseY;
		s_focus = Extras_OptionAt(g_mouseX, g_mouseY);
	}

	const enum MenuAction res = Extras_HandleKey(mentat, widgetID);

	if (extras_page == EXTRASMENU_GALLERY)
		PickGallery_Update(mentat);

	if (res != MENU_EXTRAS) {
		Audio_StopMusicUnlessMenu();
	} else if (!Audio_MusicIsPlaying()) {
		if (l_pause < curr_ticks) {
			l_pause = curr_ticks + 60 * 2;
		} else if (l_pause < curr_ticks + 60) {
			Audio_PlayMusicNextInSequence();
			mentat->desc_timer = curr_ticks;
		}
	}

	if (widgetID != 0 || curr_ticks - mentat->speaking_timer >= 3) {
		mentat->speaking_timer = curr_ticks;
		redraw = true;
	}

	return (redraw ? MENU_REDRAW : 0) | res;
}
