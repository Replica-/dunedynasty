/* actionpanel.c
 *
 * Notes about factory layout:
 *  At 320x200, widget->height is 32 >= 1 + SMALL_PRODUCTION_ICON_HEIGHT.
 *  At 320x240, widget->height is 69 >= 1 + 2 * SMALL_PRODUCTION_ICON_MIN_STRIDE.
 */

#include <assert.h>
#include <math.h>
#include <string.h>
#include "../os/common.h"
#include "enum_string.h"
#include "../os/math.h"

#include "actionpanel.h"

#include "viewport.h"
#include "../audio/audio.h"
#include "../config.h"
#include "../enhancement.h"
#include "../gfx.h"
#include "../gui/font.h"
#include "../gui/gui.h"
#include "../gui/widget.h"
#include "../input/input.h"
#include "../input/mouse.h"
#include "../net/client.h"
#include "../net/server.h"
#include "../opendune.h"
#include "../patrol.h"
#include "../pool/pool_house.h"
#include "../pool/pool_structure.h"
#include "../pool/pool_unit.h"
#include "../string.h"
#include "../table/widgetinfo.h"
#include "../replicamode.h"
#include "../timer/timer.h"
#include "../unit.h"
#include "../video/video.h"
#include "../scenario.h"

/* The lists of numbers below the buttons. */
enum {
	STATS_LEFT      = 21,
	STATS_RIGHT     = SIDEBAR_WIDTH - 5,
	STATS_MIDDLE    = (16 + SIDEBAR_WIDTH) / 2
};

enum {
	SMALL_PRODUCTION_ICON_WIDTH         = 32,
	SMALL_PRODUCTION_ICON_HEIGHT        = 24,
	SMALL_PRODUCTION_ICON_MIN_STRIDE    = 34,
	SMALL_PRODUCTION_ICON_MAX_STRIDE    = 43,
	LARGE_PRODUCTION_ICON_WIDTH         = 52,
	LARGE_PRODUCTION_ICON_HEIGHT        = 39,
	LARGE_PRODUCTION_ICON_MIN_STRIDE    = 52,
	LARGE_PRODUCTION_ICON_MAX_STRIDE    = 58,
	GRID_COLUMNS            = 2,
	GRID_GAP                = 2,
	GRID_MIN_STRIDE         = 31,
	GRID_MAX_STRIDE         = 35,
	SCROLL_BUTTON_MARGIN    = 4,
	SEND_ORDER_BUTTON_MARGIN= 2,
	PORTRAIT_NAME_HEIGHT    = 9,
	PORTRAIT_HEALTH_HEIGHT  = 8,
	PORTRAIT_MIN_HEIGHT     = 32,
	PORTRAIT_BUTTON_SIZE    = 13,
};

enum FactoryPanelLayout {
	FACTORYPANEL_LARGE_ICON_FLAG    = 0x01,
	FACTORYPANEL_SCROLL_FLAG        = 0x02,
	FACTORYPANEL_STARPORT_FLAG      = 0x04,
	FACTORYPANEL_GRID_FLAG          = 0x08, /* Two columns of large pictures. */
};

FactoryWindowItem g_factoryWindowItems[MAX_FACTORY_WINDOW_ITEMS];
int g_factoryWindowTotal;

/* The scroll buttons are two thirds of their original size, if there is the resolution for that. */
#define SCROLL_BUTTON_WIDTH     (ActionPanel_HasLargePortrait() ? 16 : 24)
#define SCROLL_BUTTON_HEIGHT    (ActionPanel_HasLargePortrait() ? 10 : 15)

static enum FactoryPanelLayout s_factory_panel_layout;
static int s_portrait_shift;     /* How much further down than usual the rest of the panel is. */
static bool s_portrait_building; /* The name and the health are on the picture. */

/*--------------------------------------------------------------*/

static void
ActionPanel_CalculateOptimalLayout(const Widget *widget, bool is_starport, bool grid)
{
	const int h = widget->height
		- 1 /* top margin. */
		- 1 /* bottom margin. */
		- (SCROLL_BUTTON_MARGIN + SCROLL_BUTTON_HEIGHT)
		- (is_starport ? SEND_ORDER_BUTTON_MARGIN : 0)
		- (is_starport ? g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE].height : 0) /* send order button. */
		;

	/* The writing on the pictures is half size, so it needs the resolution. */
	if (grid && h >= GRID_MIN_STRIDE && g_screenDiv[SCREENDIV_SIDEBAR].scalex >= 2.0f) {
		s_factory_panel_layout
			= (is_starport ? FACTORYPANEL_STARPORT_FLAG : 0)
			| (FACTORYPANEL_SCROLL_FLAG | FACTORYPANEL_GRID_FLAG);
	} else if (h >= 4 * LARGE_PRODUCTION_ICON_MIN_STRIDE) {
		/* Use large icons if possible. */
		s_factory_panel_layout
			= (is_starport ? FACTORYPANEL_STARPORT_FLAG : 0)
			| (FACTORYPANEL_SCROLL_FLAG | FACTORYPANEL_LARGE_ICON_FLAG);
	} else {
		/* Use small icons with the scroll and send order buttons if they fit. */
		s_factory_panel_layout
			= (is_starport ? FACTORYPANEL_STARPORT_FLAG : 0)
			| FACTORYPANEL_SCROLL_FLAG;
	}
}

static int
ActionPanel_ProductionListHeight(const Widget *widget)
{
	int h = widget->height - 1;

	if (s_factory_panel_layout & FACTORYPANEL_SCROLL_FLAG)
		h -= SCROLL_BUTTON_MARGIN + SCROLL_BUTTON_HEIGHT;

	if (s_factory_panel_layout & FACTORYPANEL_STARPORT_FLAG)
		h -= SEND_ORDER_BUTTON_MARGIN + g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE].height;

	return h;
}

/*--------------------------------------------------------------*/

/* Outlined text on a picture, at a part of its normal size, and smaller still
 * if it is too wide.  Align is -1 (x is its left), 0 (centre) or 1 (right).
 */
static void
ActionPanel_DrawGridText(const char *text, float x, float y, int align, float size, float max_width, uint8 fg)
{
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_SIDEBAR];

	GUI_DrawText_Wrapper("", 0, 0, fg, 0, 0x31); /* Select the font. */

	/* Whole pixels keep the letters even. */
	float scale = max(1.0f, floorf(div->scalex * size + 0.5f)) / div->scalex;
	const int width = Font_GetStringWidth(text);

	if (width * scale > max_width)
		scale = max_width / width;

	x -= (align + 1) * 0.5f * width * scale;
	x = floorf(x * div->scalex + 0.5f) / div->scalex;
	y = floorf(y * div->scaley + 0.5f) / div->scaley;

	Video_BeginScaled(x, y, scale);
	GUI_DrawText_Wrapper("%s", 0, 0, fg, 0, 0x31, text);
	Video_EndScaled();
}

/* The top of the panel has the name of what is selected, then its picture, the whole
 * of it and as wide as the panel, then its health, if there is the resolution for that.
 * Those of buildings are on the picture, which leaves more room for the construction list.
 */
bool
ActionPanel_HasLargePortrait(void)
{
	return g_screenDiv[SCREENDIV_SIDEBAR].scalex >= 2.0f;
}

/* Clicking the picture does something for some of the structures.  What is below it
 * has just been put in its usual place, and is moved down to make room.
 */
void
ActionPanel_LayoutPortrait(void)
{
	static const enum GameWidgetType commands[] = {
		GAME_WIDGET_UNIT_COMMAND_1, GAME_WIDGET_UNIT_COMMAND_2,
		GAME_WIDGET_UNIT_COMMAND_3, GAME_WIDGET_UNIT_COMMAND_4
	};

	WidgetInfo *wi = &g_table_gameWidgetInfo[GAME_WIDGET_PICTURE];
	WidgetInfo *build = &g_table_gameWidgetInfo[GAME_WIDGET_BUILD_PLACE];
	WidgetInfo *repair = &g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE];

	int building_shift = 0;

	s_portrait_shift = 0;

	if (ActionPanel_HasLargePortrait()) {
		wi->offsetY = 4 + PORTRAIT_NAME_HEIGHT;
		wi->width = repair->width;
		wi->height = wi->width * Video_PreviewHeight() / Video_PreviewWidth();

		s_portrait_shift = wi->offsetY + wi->height + PORTRAIT_HEALTH_HEIGHT + 2 - repair->offsetY;
		building_shift = s_portrait_shift - PORTRAIT_NAME_HEIGHT - PORTRAIT_HEALTH_HEIGHT;

		/* The button to repair or upgrade is on the picture, so it needs no row of its own. */
		building_shift -= build->offsetY - repair->offsetY;

		/* Leave room for two rows of the construction list. */
		const int lacking = 2 * GRID_MIN_STRIDE + SCROLL_BUTTON_MARGIN + SCROLL_BUTTON_HEIGHT + 2 - (build->height - building_shift);
		const int smaller = clamp(0, lacking, wi->height - PORTRAIT_MIN_HEIGHT);

		wi->height -= smaller;
		s_portrait_shift -= smaller;
		building_shift -= smaller;
	} else {
		wi->offsetY = 51 - 40;
		wi->width = 32;
	}

	for (unsigned int i = 0; i < lengthof(commands); i++)
		g_table_gameWidgetInfo[commands[i]].offsetY += s_portrait_shift;

	repair->offsetY += building_shift;
	build->offsetY += building_shift;
	build->height -= building_shift;
	g_table_gameWidgetInfo[GAME_WIDGET_CANCEL].offsetY = 110 - 40 + s_portrait_shift;
}

static int
ActionPanel_PortraitTop(void)
{
	return g_table_gameWidgetInfo[GAME_WIDGET_PICTURE].offsetY - (s_portrait_building ? PORTRAIT_NAME_HEIGHT : 0);
}

/* Behind the name or the health: see-through on a picture. */
static void
ActionPanel_DrawPortraitStrip(float y1, float y2)
{
	const WidgetInfo *wi = &g_table_gameWidgetInfo[GAME_WIDGET_PICTURE];
	const float x1 = wi->offsetX, x2 = wi->offsetX + wi->width;

	if (s_portrait_building) {
		Prim_FillRect_RGBA(x1, y1, x2, y2, 0x00, 0x00, 0x00, 0xA0);
	} else {
		Prim_FillRect_RGBA(x1, y1, x2, y2, 0x28, 0x28, 0x1C, 0xFF);
		Prim_FillRect_RGBA(x1 + 0.5f, y1 + 0.5f, x2 - 0.5f, y2 - 0.5f, 0x40, 0x40, 0x30, 0xFF);
	}
}

void
ActionPanel_DrawPortraitName(const char *name)
{
	const WidgetInfo *wi = &g_table_gameWidgetInfo[GAME_WIDGET_PICTURE];
	const float y = s_portrait_building ? ActionPanel_PortraitTop() : wi->offsetY - PORTRAIT_NAME_HEIGHT;

	ActionPanel_DrawPortraitStrip(y, y + PORTRAIT_NAME_HEIGHT);
	ActionPanel_DrawGridText(name, wi->offsetX + wi->width / 2.0f, y + 1.5f, 0, 0.75f, wi->width - 4, 0xF);
}

void
ActionPanel_DrawPortrait(uint16 action_type, enum ShapeID shapeID)
{
	switch (action_type) {
		case 2: /* Unit */
		case 3: /* Structure */
		case 7: /* Placement. */
			break;

		case 4: /* Attack */
			shapeID = SHAPE_ATTACK;
			break;

		case 5: /* Movement */
		case 6: /* Harvest */
			shapeID = SHAPE_MOVE;
			break;

		case 8: /* House Missile */
			shapeID = SHAPE_DEATH_HAND;
			break;

		default:
			return;
	}

	if (ActionPanel_HasLargePortrait()) {
		const WidgetInfo *wi = &g_table_gameWidgetInfo[GAME_WIDGET_PICTURE];
		Widget *picture = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, wi->index);

		s_portrait_building = (action_type == 3 || action_type == 7);

		const int y = ActionPanel_PortraitTop();

		if (picture != NULL)
			picture->offsetY = y;

		/* Keep showing the unit while its target is picked. */
		if (4 <= action_type && action_type <= 6 && g_unitActive != NULL)
			shapeID = g_table_unitInfo[g_unitActive->o.type].o.spriteID;

		/* All of it, also where there is no room for it to be as wide as the panel. */
		const float w = min((float)wi->width, (float)wi->height * Video_PreviewWidth() / Video_PreviewHeight());

		Prim_FillRect_RGBA(wi->offsetX, y, wi->offsetX + wi->width, y + wi->height, 0x20, 0x20, 0x18, 0xFF);
		Video_DrawShapePreview(shapeID, wi->offsetX + (wi->width - w) / 2, y, w, wi->height);
		Prim_Rect_RGBA(wi->offsetX + 0.25f, y + 0.25f,
				wi->offsetX + wi->width - 0.25f, y + wi->height - 0.25f, 0x20, 0x20, 0x18, 0xFF, 0.5f);
		return;
	}

	Shape_Draw(shapeID, 2, 9, WINDOWID_ACTIONPANEL_FRAME, 0x4000);
}

void
ActionPanel_DrawHealthBar(int curr, int max)
{
	const WidgetProperties *wi = &g_widgetProperties[WINDOWID_ACTIONPANEL_FRAME];

	if (curr > max)
		curr = max;

	if (max < 1)
		max = 1;

	if (ActionPanel_HasLargePortrait()) {
		const WidgetInfo *pi = &g_table_gameWidgetInfo[GAME_WIDGET_PICTURE];
		const float left = pi->offsetX + 2.0f;
		const float bar_w = pi->width - 34.0f;
		const float top = ActionPanel_PortraitTop() + pi->height - (s_portrait_building ? PORTRAIT_HEALTH_HEIGHT : 0);
		const float bottom = top + PORTRAIT_HEALTH_HEIGHT;
		const float part = (float)max(0, curr) / max;
		char text[16];

		ActionPanel_DrawPortraitStrip(top, bottom);
		Prim_FillRect_RGBA(left, top + 2.0f, left + bar_w, bottom - 2.5f, 0x30, 0x30, 0x30, 0xFF);

		if (part > 0.5f) {
			Prim_FillRect_RGBA(left, top + 2.0f, left + bar_w * part, bottom - 2.5f, 0x54, 0xE0, 0x54, 0xFF);
		} else if (part > 0.25f) {
			Prim_FillRect_RGBA(left, top + 2.0f, left + bar_w * part, bottom - 2.5f, 0xF8, 0xD8, 0x30, 0xFF);
		} else {
			Prim_FillRect_RGBA(left, top + 2.0f, left + bar_w * part, bottom - 2.5f, 0xE8, 0x30, 0x20, 0xFF);
		}

		snprintf(text, sizeof(text), "%d/%d", max(0, curr), max);
		ActionPanel_DrawGridText(text, pi->offsetX + pi->width - 1.5f, top + 1.0f, 1, 0.75f, 29.0f, 0xF);
		return;
	}

	const int x = wi->xBase + 45;
	const int y = wi->yBase + 10;
	const int w = max(1, 24 * curr / max);
	const int h = 7;

	uint8 colour = 4;
	if (curr <= max / 2) colour = 5;
	if (curr <= max / 4) colour = 8;

	Prim_DrawBorder(x - 1, y - 1, 24 + 2, h + 2, 1, false, true, 1);
	Prim_FillRect_i(x, y, x + w - 1, y + h - 1, colour);

	Shape_Draw(SHAPE_HEALTH_INDICATOR, 44, 18, WINDOWID_ACTIONPANEL_FRAME, 0x4000);
	GUI_DrawText_Wrapper(String_Get_ByIndex(STR_DMG), wi->xBase + 48, wi->yBase + 23, 29, 0, 0x11);
}

/* The buttons in the panel, with thinner edges and smaller text than those of
 * the original game.  The one in use looks pushed in.
 */
void
ActionPanel_DrawButton(const Widget *w, const char *text, uint8 fg)
{
	const bool pushed = w->state.selected || w->state.hover2;
	const float x1 = w->offsetX, y1 = w->offsetY;
	const float x2 = x1 + w->width, y2 = y1 + w->height;
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_SIDEBAR];
	const float scale = max(1.0f, floorf(div->scalex * 0.75f + 0.5f)) / div->scalex;

	Prim_FillRect_RGBA(x1, y1, x2, y2, 0x28, 0x28, 0x1C, 0xFF);

	if (pushed) {
		Prim_FillRect_RGBA(x1 + 0.5f, y1 + 0.5f, x2 - 0.5f, y2 - 0.5f, 0x4C, 0x4C, 0x38, 0xFF);
		Prim_FillRect_RGBA(x1 + 1.0f, y1 + 1.0f, x2 - 0.5f, y2 - 0.5f, 0x68, 0x68, 0x4C, 0xFF);
	} else {
		Prim_FillRect_RGBA(x1 + 0.5f, y1 + 0.5f, x2 - 0.5f, y2 - 0.5f, 0x74, 0x74, 0x58, 0xFF);
		Prim_FillRect_RGBA(x1 + 0.5f, y1 + 0.5f, x2 - 1.0f, y2 - 1.0f, 0xEC, 0xEC, 0xC8, 0xFF);
		Prim_FillRect_RGBA(x1 + 1.0f, y1 + 1.0f, x2 - 1.0f, y2 - 1.0f, 0xA4, 0xA6, 0x80, 0xFF);
		Prim_FillRect_RGBA(x1 + 1.0f, y1 + 1.0f, x2 - 1.0f, (y1 + y2) / 2, 0xB4, 0xB6, 0x90, 0xFF);
	}

	GUI_DrawText_Wrapper("", 0, 0, fg, 0, 0x31); /* Select the font. */
	ActionPanel_DrawGridText(text, (x1 + x2) / 2, (y1 + y2 - g_fontCurrent->height * scale) / 2, 0, 0.75f, w->width - 4, fg);
}

typedef struct StatsRow {
	const char *label;
	int value;
	bool alert;
} StatsRow;

/* The button to repair or upgrade a building, as a sign on its picture: an arrow up, or a spanner. */
void
ActionPanel_DrawRepairUpgradeButton(Widget *w)
{
	const WidgetInfo *wi = &g_table_gameWidgetInfo[GAME_WIDGET_PICTURE];
	const bool upgrade = (w->stringID == STR_UPGRADE || w->stringID == STR_UPGRADING);
	const bool busy = (w->stringID == STR_UPGRADING || w->stringID == STR_REPAIRING);
	const bool pushed = w->state.hover2;

	w->offsetX = wi->offsetX + wi->width - PORTRAIT_BUTTON_SIZE - 2;
	w->offsetY = ActionPanel_PortraitTop() + PORTRAIT_NAME_HEIGHT + 1;
	w->width = PORTRAIT_BUTTON_SIZE;
	w->height = PORTRAIT_BUTTON_SIZE;
	GUI_Widget_SetShortcuts(w);

	const float x = w->offsetX, y = w->offsetY, size = PORTRAIT_BUTTON_SIZE;

	Prim_FillRect_RGBA(x, y, x + size, y + size, 0x10, 0x10, 0x0C, 0xFF);
	Prim_FillRect_RGBA(x + 0.5f, y + 0.5f, x + size - 0.5f, y + size - 0.5f, 0xEC, 0xEC, 0xC8, 0xFF);

	if (busy || pushed) {
		Prim_FillRect_RGBA(x + 1.0f, y + 1.0f, x + size - 1.0f, y + size - 1.0f, 0x30, 0x30, 0x24, 0xFF);
	} else {
		Prim_FillRect_RGBA(x + 1.0f, y + 1.0f, x + size - 1.0f, y + size - 1.0f, 0x5C, 0x5E, 0x46, 0xFF);
	}

	/* It pulses while the work goes on. */
	const float glow = busy ? 0.70f + 0.30f * sinf(Timer_GetTicks() * 0.10f) : 1.0f;
	const unsigned char r = (upgrade ? 0xFF : 0x70) * glow;
	const unsigned char g = (upgrade ? 0xD0 : 0xF0) * glow;
	const unsigned char b = (upgrade ? 0x38 : 0x60) * glow;
	const float cx = x + size / 2;

	/* First its shadow. */
	for (int i = 0; i < 2; i++) {
		const float d = (i == 0) ? 0.5f : 0.0f;
		const unsigned char cr = (i == 0) ? 0 : r, cg = (i == 0) ? 0 : g, cb = (i == 0) ? 0 : b;

		if (upgrade) {
			Prim_FillTriangle_RGBA(cx + d, y + 2.5f + d, cx - 4.0f + d, y + 7.0f + d, cx + 4.0f + d, y + 7.0f + d, cr, cg, cb, 0xFF);
			Prim_FillRect_RGBA(cx - 1.5f + d, y + 7.0f + d, cx + 1.5f + d, y + 10.5f + d, cr, cg, cb, 0xFF);
		} else {
			/* The handle, and two jaws at its end. */
			const float hx = x + 8.25f + d, hy = y + 4.75f + d;
			const float ex = x + 3.25f + d, ey = y + 9.75f + d;

			Prim_FillTriangle_RGBA(hx - 0.9f, hy - 0.9f, hx + 0.9f, hy + 0.9f, ex + 0.9f, ey + 0.9f, cr, cg, cb, 0xFF);
			Prim_FillTriangle_RGBA(hx - 0.9f, hy - 0.9f, ex + 0.9f, ey + 0.9f, ex - 0.9f, ey - 0.9f, cr, cg, cb, 0xFF);

			/* A ring that is open towards the upper right. */
			for (int k = 0; k < 18; k++) {
				const float a0 = 3.14159f * (-0.25f + 0.22f + 1.56f * k / 18.0f);
				const float a1 = 3.14159f * (-0.25f + 0.22f + 1.56f * (k + 1) / 18.0f);
				const float in = 1.1f, out = 2.9f;

				Prim_FillTriangle_RGBA(hx + in * cosf(a0), hy + in * sinf(a0), hx + out * cosf(a0), hy + out * sinf(a0),
						hx + out * cosf(a1), hy + out * sinf(a1), cr, cg, cb, 0xFF);
				Prim_FillTriangle_RGBA(hx + in * cosf(a0), hy + in * sinf(a0), hx + out * cosf(a1), hy + out * sinf(a1),
						hx + in * cosf(a1), hy + in * sinf(a1), cr, cg, cb, 0xFF);
			}
		}
	}
}

/* A titled list of numbers.  The title is at y.
 * @return The bottom of the list.
 */
static int
ActionPanel_DrawStats(int y, const char *title, const StatsRow *rows, int num_rows)
{
	const WidgetProperties *wi = &g_widgetProperties[WINDOWID_ACTIONPANEL_FRAME];

	if (!ActionPanel_HasLargePortrait()) {
		const int fh = g_fontCurrent->height;
		const int available = (wi->height - (y - 8 + 2 * fh)) / fh;

		if (available < 1)
			return y;

		num_rows = min(num_rows, available);
		Prim_Hline(STATS_LEFT, y + 7, STATS_RIGHT, 16);
		GUI_DrawText_Wrapper("%s", STATS_MIDDLE, y, 29, 0, 0x111, title);

		for (int i = 0; i < num_rows; i++) {
			GUI_DrawText_Wrapper("%s:", STATS_LEFT, y - 8 + (2 + i) * fh, 29, 0, 0x11, rows[i].label);
			GUI_DrawText_Wrapper("%d", STATS_RIGHT, y - 8 + (2 + i) * fh, rows[i].alert ? 6 : 29, 0, 0x211, rows[i].value);
		}

		return y - 8 + (2 + num_rows) * fh;
	}

	const int row_h = 8, title_h = 9;
	const int x1 = 18, x2 = SIDEBAR_WIDTH - 2;

	num_rows = min(num_rows, (wi->yBase + wi->height - 3 - y - title_h) / row_h);
	if (num_rows < 1)
		return y;

	const int bottom = y + title_h + num_rows * row_h + 1;

	/* Sunk into the panel, as the construction list is. */
	Prim_FillRect_RGBA(x1, y, x2, bottom, 0xEC, 0xEC, 0xC8, 0xFF);
	Prim_FillRect_RGBA(x1, y, x2 - 0.5f, bottom - 0.5f, 0x38, 0x38, 0x28, 0xFF);
	Prim_FillRect_RGBA(x1 + 0.5f, y + 0.5f, x2 - 0.5f, y + title_h, 0x40, 0x40, 0x30, 0xFF);
	Prim_FillRect_RGBA(x1 + 0.5f, y + title_h, x2 - 0.5f, bottom - 0.5f, 0x68, 0x68, 0x4C, 0xFF);
	ActionPanel_DrawGridText(title, (x1 + x2) / 2.0f, y + 1.5f, 0, 0.75f, x2 - x1 - 4, 0xF);

	for (int i = 0; i < num_rows; i++) {
		const float ry = y + title_h + i * row_h;

		if (i & 1)
			Prim_FillRect_RGBA(x1 + 0.5f, ry, x2 - 0.5f, ry + row_h, 0x5A, 0x5A, 0x42, 0xFF);

		ActionPanel_DrawGridText(rows[i].label, x1 + 3, ry + 1.0f, -1, 0.75f, 50, 16);

		char value[12];
		snprintf(value, sizeof(value), "%d", rows[i].value);
		ActionPanel_DrawGridText(value, x2 - 3, ry + 1.0f, 1, 0.75f, 28, rows[i].alert ? 6 : 0xF);
	}

	return bottom;
}

/* Replica: the player's repair yard that is selected, if there is a unit in it to send out. */
static Structure *
ActionPanel_RepairToEject(void)
{
	if (!g_replicaMode || Unit_GetForActionPanel() != NULL)
		return NULL;

	Structure *s = Structure_Get_ByPackedTile(g_selectionPosition);

	return (s != NULL && s->o.type == STRUCTURE_REPAIR && s->o.houseID == g_playerHouseID && s->o.linkedID != 0xFF) ? s : NULL;
}

void
ActionPanel_DrawStructureDescription(Structure *s)
{
	const StructureInfo *si = &g_table_structureInfo[s->o.type];
	const Object *o = &s->o;
	const ObjectInfo *oi = &si->o;
	const House *h = House_Get_ByIndex(s->o.houseID);

	/* Position to draw text so that it is not overlapped by the
	 * repair/upgrade button.  When the button is 10 pixels tall, as
	 * in the original game, y = 40.
	 */
	const int y
		= g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE].offsetY
		+ g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE].height + 2 - 8;

	switch (o->type) {
		case STRUCTURE_SLAB_1x1:
		case STRUCTURE_SLAB_2x2:
		case STRUCTURE_SLAB_3x2:
		case STRUCTURE_PALACE:
		case STRUCTURE_LIGHT_VEHICLE:
		case STRUCTURE_HEAVY_VEHICLE:
		case STRUCTURE_HIGH_TECH:
		case STRUCTURE_HOUSE_OF_IX:
		case STRUCTURE_WOR_TROOPER:
		case STRUCTURE_CONSTRUCTION_YARD:
		case STRUCTURE_BARRACKS:
		case STRUCTURE_WALL:
		case STRUCTURE_TURRET:
		case STRUCTURE_ROCKET_TURRET:
			return;

		case STRUCTURE_REPAIR:
			{
				uint16 percent;
				uint16 steps;
				Unit *u;

				u = Structure_GetLinkedUnit(s);
				if (u == NULL) break;

				steps = g_table_unitInfo[u->o.type].o.buildTime / 4;
				percent = (steps - (s->countDown >> 8)) * 100 / steps;

				Video_DrawShapePreview(g_table_unitInfo[u->o.type].o.spriteID, STATS_LEFT, y + 9, STATS_RIGHT - STATS_LEFT, 26);

				const int wait = Structure_GetRepairWaitSeconds(s);
				const int text_x = g_replicaMode ? (STATS_LEFT + STATS_RIGHT) / 2 : 18;
				const uint16 text_flags = g_replicaMode ? 0x111 : 0x11; /* Centred, or as in Dune II. */

				if (wait > 0)
					GUI_DrawText_Wrapper("Pickup %d", text_x, y + 36, 29, 0, text_flags, wait);
				else
					GUI_DrawText_Wrapper(String_Get_ByIndex(STR_D_DONE), text_x, y + 36, 29, 0, text_flags, percent);

				Widget *eject = ActionPanel_GetLocateButton();

				if (eject != NULL && ActionPanel_RepairToEject() == s) {
					eject->offsetY = y + 36 + 11;
					eject->state.selected = false;
					GUI_Widget_MakeVisible(eject);
				}
			}
			break;

		case STRUCTURE_WINDTRAP:
			{
				uint16 powerOutput = o->hitpoints * -si->powerUsage / oi->hitpoints;
				uint16 powerAverage = (h->windtrapCount == 0) ? 0 : h->powerUsage / h->windtrapCount;
				uint8 fg = (powerOutput >= powerAverage) ? 29 : 6;

				if (enhancement_fix_typos && (g_gameConfig.language == LANGUAGE_ENGLISH)) {
					const StatsRow rows[] = {
						{ "Needed", powerAverage, false },
						{ "Output", powerOutput, powerOutput < powerAverage }
					};
					ActionPanel_DrawStats(y + 8, "Power Info", rows, lengthof(rows));
				} else {
					Prim_Hline(STATS_LEFT, y + 15, STATS_RIGHT, 16);
					GUI_DrawText_Wrapper(String_Get_ByIndex(STR_POWER_INFONEEDEDOUTPUT), 18, y + 8, 29, 0, 0x11);
					GUI_DrawText_Wrapper("%d", 62, y + 2 * g_fontCurrent->height, 29, 0, 0x11, powerAverage);
					GUI_DrawText_Wrapper("%d", 62, y + 3 * g_fontCurrent->height, fg, 0, 0x11, powerOutput);
				}
			}
			break;

		case STRUCTURE_STARPORT:
			if (h->starportLinkedID != 0xFFFF) {
				GUI_DrawText_Wrapper(String_Get_ByIndex(STR_FRIGATEARRIVAL_INTMINUS_D), 18, y + 8, 29, 0, 0x11, h->starportTimeLeft);
			} else {
				/* GUI_DrawText_Wrapper(String_Get_ByIndex(STR_FRIGATE_INORBIT_ANDAWAITINGORDER), 18, y + 8, 29, 0, 0x11); */
			}
			break;

		case STRUCTURE_REFINERY:
		case STRUCTURE_SILO:
			{
				uint16 creditsStored;

				creditsStored = h->credits * si->creditsStorage / h->creditsStorage;
				if (h->credits > h->creditsStorage) creditsStored = si->creditsStorage;

				if (enhancement_fix_typos && (g_gameConfig.language == LANGUAGE_ENGLISH)) {
					const StatsRow rows[] = {
						{ "Holds", creditsStored, false },
						{ "Max", (si->creditsStorage / 100) * 100, false }
					};
					ActionPanel_DrawStats(y + 8, "Spice", rows, lengthof(rows));
				} else {
					Prim_Hline(STATS_LEFT, y + 15, STATS_RIGHT, 16);
					GUI_DrawText_Wrapper(String_Get_ByIndex(STR_SPICEHOLDS_4DMAX_4D), 18, y + 8, 29, 0, 0x11, creditsStored, (si->creditsStorage <= 1000) ? si->creditsStorage : 1000);
				}
			}
			break;

		case STRUCTURE_OUTPOST:
			{
				int bottom = y + 8 + 24;

				if (enhancement_fix_typos && (g_gameConfig.language == LANGUAGE_ENGLISH)) {
					const StatsRow rows[] = {
						{ "Friend", h->unitCountAllied, false },
						{ "Enemy", h->unitCountEnemy, false }
					};
					bottom = ActionPanel_DrawStats(y + 8, "Radar Scan", rows, lengthof(rows));
				} else {
					Prim_Hline(STATS_LEFT, y + 15, STATS_RIGHT, 16);
					GUI_DrawText_Wrapper(String_Get_ByIndex(STR_RADAR_SCANFRIEND_2DENEMY_2D), 18, y + 8, 29, 0, 0x11, h->unitCountAllied, h->unitCountEnemy);
				}
				if (enhancement_show_outpost_unit_info || g_campaign_selected == CAMPAIGNID_SKIRMISH || g_campaign_selected == CAMPAIGNID_MULTIPLAYER) {

					/* Count units, including units in production and units deviated. */
					int units_total = 0;
					int units_not_on_map = 0;

					for (int i = 0; i < g_unitFindCount; i++) {
						Unit *u = g_unitFindArray[i];

						if (u == NULL)
							continue;

						if ((u->o.houseID == g_playerHouseID) && (u->o.type < UNIT_MISSILE_HOUSE)) {
							units_total++;

							if (u->o.flags.s.isNotOnMap) {
								units_not_on_map++;
							}						
						}
					}

					const StatsRow rows[] = {
						{ "Active", units_total - units_not_on_map, false },
						{ "Standby", units_not_on_map, false },
						{ "Max", h->unitCountMax, h->unitCountMax < units_total }
					};
					ActionPanel_DrawStats(bottom + 2, "Unit Control", rows, lengthof(rows));
				}
			}
			break;
	}
}

#define LOCATE_WIDGET_INDEX 60

static bool
ActionPanel_LocateClick(Widget *w)
{
	VARIABLE_NOT_USED(w);

	const Structure *repair = ActionPanel_RepairToEject();

	if (repair != NULL) {
		Client_Send_EjectRepairFacility(&repair->o);
		return true;
	}

	const Unit *ref = Unit_GetForActionPanel();

	if (ref != NULL && Unit_GetHouseID(ref) != g_playerHouseID)
		Viewport_LocateToggle(ref);

	return true;
}

/* A click on the Locate button.  The widget system did not deliver clicks to
 * it, so the game loop passes mouse button presses on to this before the
 * widgets get them.
 * @return True if the click was on the button, and has been used.
 */
bool
ActionPanel_HandleLocateKey(uint16 key)
{
	Widget *locate = ActionPanel_GetLocateButton();

	if (key != SCANCODE_MOUSE_LMB || locate == NULL || locate->flags.invisible)
		return false;

	if (!Mouse_InRegion_Div(locate->div, locate->offsetX, locate->offsetY,
			locate->offsetX + locate->width - 1, locate->offsetY + locate->height - 1))
		return false;

	ActionPanel_LocateClick(locate);
	return true;
}

/* Drawn like the unit command buttons (GUI_Widget_TextButton2_Draw), but
 * with its own text.
 */
static void
ActionPanel_DrawLocateButton(Widget *w)
{
	const Screen oldScreenID = g_screenActiveID;
	const bool eject = (ActionPanel_RepairToEject() != NULL);
	const bool active = !eject && Viewport_LocateActive(Unit_GetForActionPanel());
	const char *text = eject ? "Eject" : active ? "Hide" : "Target";
	const bool buttonDown = w->state.hover2;
	int y = w->offsetY;

	if (oldScreenID == SCREEN_0)
		GFX_Screen_SetActive(SCREEN_1);

	if (ActionPanel_HasLargePortrait()) {
		ActionPanel_DrawButton(w, text, active ? 0x6 : (buttonDown ? 0xE : 0xF));

		if (oldScreenID == SCREEN_0)
			GFX_Screen_SetActive(SCREEN_0);
		return;
	}

	Prim_DrawBorder(w->offsetX, w->offsetY, w->width, w->height, 1, true, true, buttonDown ? 0 : 1);

	/* 20% taller pixels. */
	y += (w->height >= 12) ? 2 : 1;

	GUI_DrawText_Wrapper(text,
			w->offsetX + w->width / 2, y,
			active ? 0x6 : (buttonDown ? 0xE : 0xF), 0, 0x121);

	if (oldScreenID == SCREEN_0)
		GFX_Screen_SetActive(SCREEN_0);
}

/* The button under the stats of an enemy unit that points at it with a line, and the one
 * that sends a unit out of the repair yard.
 * It is made like the unit command buttons, and is linked to the game
 * widgets again whenever those have been rebuilt.
 */
Widget *
ActionPanel_GetLocateButton(void)
{
	static Widget *locate;

	const Widget *base = GUI_Widget_Get_ByIndex(g_widgetLinkedListHead, 8);

	if (base == NULL)
		return NULL;

	/* Rebuilding the game widgets frees this one along with the rest, so if it
	 * is no longer in the list the pointer is stale: make a new one.  A new
	 * widget (e.g. the Mentat button) can be allocated at the freed address,
	 * so the index has to match too.
	 */
	bool linked = false;
	for (const Widget *w = g_widgetLinkedListHead; w != NULL; w = w->next) {
		if (w == locate && w->index == LOCATE_WIDGET_INDEX) {
			linked = true;
			break;
		}
	}

	if (!linked)
		locate = NULL;

	if (locate == NULL) {
		locate = GUI_Widget_Allocate(LOCATE_WIDGET_INDEX, 0, base->offsetX, base->offsetY, -2, STR_NULL);
		locate->parentID = base->parentID;
		locate->div = base->div;
		locate->flags = base->flags;
		locate->flags.invisible = true;
		locate->width = base->width;
		locate->height = base->height;
		locate->drawParameterNormal.proc = ActionPanel_DrawLocateButton;
		locate->drawParameterSelected.proc = ActionPanel_DrawLocateButton;
		locate->drawParameterDown.proc = ActionPanel_DrawLocateButton;
		locate->clickProc = NULL; /* Clicks come in through ActionPanel_HandleLocateKey. */
	}

	if (!linked)
		g_widgetLinkedListHead = GUI_Widget_Link(g_widgetLinkedListHead, locate);

	return locate;
}

/* Where a command button goes.  Four have their usual places.  Six are a little closer
 * together, if there is room for that and the statistics, or else in two columns.
 */
static void
ActionPanel_CommandPlace(int i, int count, int *x, int *y, int *w, int *h)
{
	const WidgetInfo *first = &g_table_gameWidgetInfo[GAME_WIDGET_UNIT_COMMAND_1];
	const WidgetInfo *second = &g_table_gameWidgetInfo[GAME_WIDGET_UNIT_COMMAND_2];
	const int usual = second->offsetY - first->offsetY;
	const WidgetProperties *wi = &g_widgetProperties[WINDOWID_ACTIONPANEL_FRAME];
	const int stats = 3 + 9 + 5 * 8 + 1;    /* A gap, the title and five rows. */
	const int pitch = min(usual, (wi->yBase + wi->height - 3 - first->offsetY - stats) / max(1, count));

	*x = first->offsetX;
	*w = first->width;
	*h = first->height;

	if (count <= 4) {
		*y = first->offsetY + usual * i;
	} else if (ActionPanel_HasLargePortrait() && pitch >= 10) {
		*y = first->offsetY + pitch * i;
		*h = min(*h, pitch - 1);
	} else if (!ActionPanel_HasLargePortrait() && i >= 4) {
		/* The letters can't be made smaller here: "Area Guard" needs the whole width. */
		*y = first->offsetY + usual * (i - 2);
	} else {
		*w = (first->width - 2) / 2;
		*x += (i % 2) * (*w + 2);
		*y = first->offsetY + usual * (i / 2);
	}
}

void
ActionPanel_LayoutCommands(Widget **buttons, int count)
{
	for (int i = 0; i < count; i++) {
		int x, y, w, h;

		ActionPanel_CommandPlace(i, count, &x, &y, &w, &h);
		buttons[i]->offsetX = x;
		buttons[i]->offsetY = y;
		buttons[i]->width = w;
		buttons[i]->height = h;
	}
}

/* Statistics of the selected unit, below the command buttons.  Drawn in
 * the style of the structure descriptions (header, line, label: value).
 * For an enemy unit, a Locate button follows the stats.
 */
void
ActionPanel_DrawUnitStats(const Unit *u)
{
	const UnitInfo *ui = &g_table_unitInfo[u->o.type];
	const WidgetProperties *wi = &g_widgetProperties[WINDOWID_ACTIONPANEL_FRAME];
	/* Enemy units have no commands, only the Locate button above the stats. */
	const bool enemy = (Unit_GetHouseID(u) != g_playerHouseID);
	enum UnitActionType orders[MAX_UNIT_ORDERS];
	const int count = enemy ? 4 : Patrol_GetOrders(u, orders);
	int x, y, w, h;

	ActionPanel_CommandPlace((enemy && !g_debugGame) ? 0 : count - 1, count, &x, &y, &w, &h);
	y += h + 3;

	StatsRow rows[5];
	int num_rows = 0;

	memset(rows, 0, sizeof(rows));

	if (ui->damage != 0) {
		rows[num_rows].label = "Damage";
		rows[num_rows++].value = ui->damage;
		rows[num_rows].label = "Range";
		rows[num_rows++].value = ui->fireDistance;
	}

	rows[num_rows].label = "Sight";
	rows[num_rows++].value = Unit_GetSight(u->o.type);

	if (ui->movingSpeedFactor != 0) {
		rows[num_rows].label = "Speed";
		rows[num_rows++].value = ui->movingSpeedFactor * 100 / 256;
	}

	rows[num_rows].label = "Cost";
	rows[num_rows++].value = Unit_GetPrice(Unit_GetHouseID(u), u->o.type);

	const int bottom = ActionPanel_DrawStats(y, "Unit Stats", rows, num_rows);
	if (bottom == y)
		return;

	/* The Locate button, if it fits below the stats. */
	Widget *locate = ActionPanel_GetLocateButton();

	if (locate != NULL && Unit_GetHouseID(u) != g_playerHouseID) {
		const int buttonY = bottom + 3;

		if (buttonY + locate->height <= wi->height - 1) {
			locate->offsetY = buttonY;
			GUI_Widget_MakeVisible(locate);

			if (Viewport_LocateActive(u)) {
				GUI_Widget_MakeSelected(locate, false);
			} else {
				locate->state.selected = false;
			}
		}
	}
}

void
ActionPanel_DrawActionDescription(uint16 stringID, int x, int y, uint8 fg)
{
	GUI_DrawText_Wrapper(String_Get_ByIndex(stringID), x, y + s_portrait_shift, fg, 0, 0x11);
}

void
ActionPanel_DrawMissileCountdown(uint8 fg, int count)
{
	if (count <= 0)
		count = 0;

	GUI_DrawText_Wrapper(String_Get_ByIndex(STR_PICK_TARGETTMINUS_D), 19, 44 + s_portrait_shift, fg, 0, 0x11, count);
}

/*--------------------------------------------------------------*/

static int
ActionPanel_ProductionButtonStride(const Widget *widget, int *ret_items_per_screen)
{
	const int h = ActionPanel_ProductionListHeight(widget);

	if (s_factory_panel_layout & FACTORYPANEL_GRID_FLAG) {
		const int rows = max(1, h / GRID_MIN_STRIDE);

		if (ret_items_per_screen != NULL)
			*ret_items_per_screen = GRID_COLUMNS * rows;

		return min(h / rows, GRID_MAX_STRIDE);
	}

	const int min_item_height = (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) ? LARGE_PRODUCTION_ICON_MIN_STRIDE : SMALL_PRODUCTION_ICON_MIN_STRIDE;
	const int max_item_height = (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) ? LARGE_PRODUCTION_ICON_MAX_STRIDE : SMALL_PRODUCTION_ICON_MAX_STRIDE;
	const int items_per_screen = h / max_item_height;

	/* Try to squeeze in 1 more item. */
	int reth = h / (items_per_screen + 1);
	if (reth < min_item_height)
		reth = max_item_height;

	if (ret_items_per_screen != NULL)
		*ret_items_per_screen = h / reth;

	return reth;
}

static void
ActionPanel_ProductionButtonDimensions(const Widget *widget, const Structure *s,
		int item, int *x1, int *y1, int *x2, int *y2, int *w, int *h)
{
	int items_per_screen;
	const int stride = ActionPanel_ProductionButtonStride(widget, &items_per_screen);

	/* The palace has one large picture. */
	if ((s_factory_panel_layout & FACTORYPANEL_GRID_FLAG) && s->o.type == STRUCTURE_PALACE) {
		const int pw = widget->width - 4;
		const int ph = min(46, widget->height - 14);

		if (x1 != NULL) *x1 = widget->offsetX + 2;
		if (y1 != NULL) *y1 = widget->offsetY + 2;
		if (x2 != NULL) *x2 = widget->offsetX + 2 + pw - 1;
		if (y2 != NULL) *y2 = widget->offsetY + 2 + ph - 1;
		if (w != NULL) *w = pw;
		if (h != NULL) *h = ph;
		return;
	}

	if (s_factory_panel_layout & FACTORYPANEL_GRID_FLAG) {
		const int gw = (widget->width - 2 - GRID_GAP * (GRID_COLUMNS - 1)) / GRID_COLUMNS;
		const int gh = stride - GRID_GAP;
		const int row = item / GRID_COLUMNS + s->factoryOffsetY / stride;
		/* Of the last row there may be only a part. */
		const bool visible = (0 <= row && 2 + stride * row + 4 <= ActionPanel_ProductionListHeight(widget));
		const int gx = widget->offsetX + 1 + (gw + GRID_GAP) * (item % GRID_COLUMNS);
		/* Rows scrolled out of the list can be neither seen nor clicked. */
		const int gy = visible ? (widget->offsetY + 2 + stride * row) : -1000;

		if (x1 != NULL) *x1 = gx;
		if (y1 != NULL) *y1 = gy;
		if (x2 != NULL) *x2 = gx + gw - 1;
		if (y2 != NULL) *y2 = gy + gh - 1;
		if (w != NULL) *w = gw;
		if (h != NULL) *h = gh;
		return;
	}

	const int width  = (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) ? LARGE_PRODUCTION_ICON_WIDTH  : SMALL_PRODUCTION_ICON_WIDTH;
	const int height = (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) ? LARGE_PRODUCTION_ICON_HEIGHT : SMALL_PRODUCTION_ICON_HEIGHT;
	const int x = (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) ? (widget->offsetX + (widget->width - LARGE_PRODUCTION_ICON_WIDTH) / 2) : (widget->offsetX + 2);
	const int widget_padding = ActionPanel_ProductionListHeight(widget) - items_per_screen * stride;
	int y = widget->offsetY + 1 + s->factoryOffsetY + stride * item;

	if (items_per_screen <= 0) {
		y += (widget_padding - height) / 2;
	} else {
		const int item_padding = stride - 6 - 2 - height;
		y += (widget_padding + item_padding) / 2 + 6 + 2;
	}

	if (x1 != NULL) *x1 = x;
	if (y1 != NULL) *y1 = y;
	if (x2 != NULL) *x2 = x + width - 1;
	if (y2 != NULL) *y2 = y + height - 1;
	if (w != NULL) *w = width;
	if (h != NULL) *h = height;
}

static void
ActionPanel_ScrollButtonDimensions(const Widget *widget, bool up,
		int *x1, int *y1, int *x2, int *y2)
{
	int x, y;

	x = widget->offsetX + widget->width / 2 + (up ? -(SCROLL_BUTTON_WIDTH + 1) : 1);
	y = widget->offsetY + ActionPanel_ProductionListHeight(widget) + SCROLL_BUTTON_MARGIN / 2;

	if (x1 != NULL) *x1 = x;
	if (y1 != NULL) *y1 = y;
	if (x2 != NULL) *x2 = x + SCROLL_BUTTON_WIDTH  - 1;
	if (y2 != NULL) *y2 = y + SCROLL_BUTTON_HEIGHT - 1;
}

static void
ActionPanel_SendOrderButtonDimensions(const Widget *widget,
		int *x1, int *y1, int *x2, int *y2, int *w, int *h)
{
	if (x1 != NULL) *x1 = widget->offsetX;
	if (y1 != NULL) *y1 = widget->offsetY + widget->height - g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE].height;
	if (x2 != NULL) *x2 = widget->offsetX + widget->width  - 1;
	if (y2 != NULL) *y2 = widget->offsetY + widget->height - 1;
	if (w  != NULL) *w = widget->width;
	if (h  != NULL) *h = g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE].height;
}

static void
ActionPanel_ClampFactoryScrollOffset(const Widget *widget, Structure *s)
{
	int items_per_screen;
	const int stride = ActionPanel_ProductionButtonStride(widget, &items_per_screen);
	const int first_item = g_factoryWindowTotal - (items_per_screen <= 1 ? 1 : items_per_screen);
	int y1;

	if (s_factory_panel_layout & FACTORYPANEL_GRID_FLAG) {
		const int hidden_rows = (max(0, first_item) + GRID_COLUMNS - 1) / GRID_COLUMNS;

		s->factoryOffsetY = stride * clamp(-hidden_rows, s->factoryOffsetY / stride, 0);
		return;
	}

	ActionPanel_ProductionButtonDimensions(widget, s, first_item, NULL, &y1, NULL, NULL, NULL, NULL);

	if (y1 < widget->offsetY + 16)
		s->factoryOffsetY = -stride * first_item;

	if (s->factoryOffsetY > 0)
		s->factoryOffsetY = 0;
}

/* Is there more of the list above (delta 1) or below (delta -1)? */
static bool
ActionPanel_CanScroll(const Widget *widget, Structure *s, int delta)
{
	const int stride = ActionPanel_ProductionButtonStride(widget, NULL);
	const int old = s->factoryOffsetY;

	s->factoryOffsetY = stride * (old / stride + delta);
	ActionPanel_ClampFactoryScrollOffset(widget, s);

	const bool moved = (delta > 0) ? (s->factoryOffsetY > old) : (s->factoryOffsetY < old);

	s->factoryOffsetY = old;
	return moved;
}

static bool
ActionPanel_ScrollFactory(const Widget *widget, Structure *s)
{
	int delta = g_mouseDZ;
	int x1, y1, x2, y2;

	ActionPanel_ScrollButtonDimensions(widget, true, &x1, &y1, &x2, &y2);
	if ((widget->state.buttonState & 0x44) && Mouse_InRegion_Div(widget->div, x1, y1, x2, y2))
		delta = 1;

	ActionPanel_ScrollButtonDimensions(widget, false, &x1, &y1, &x2, &y2);
	if ((widget->state.buttonState & 0x44) && Mouse_InRegion_Div(widget->div, x1, y1, x2, y2))
		delta = -1;

	if (delta == 0)
		return false;

	const int stride = ActionPanel_ProductionButtonStride(widget, NULL);

	s->factoryOffsetY = stride * (s->factoryOffsetY / stride + delta);
	ActionPanel_ClampFactoryScrollOffset(widget, s);

	return true;
}

void
ActionPanel_BeginPlacementMode(void)
{
	Structure *ns = Structure_Get_ByIndex(g_playerHouse->structureActiveID);

	g_structureActive = ns;
	g_structureActiveType = ns->o.type;
	g_selectionState = Structure_IsValidBuildLocation(g_playerHouseID, g_selectionRectanglePosition, g_structureActiveType);
	g_structureActivePosition = g_selectionPosition;

	GUI_ChangeSelectionType(SELECTIONTYPE_PLACE);
}

bool
ActionPanel_ClickFactory(const Widget *widget, Structure *s, uint16 scancode)
{
	if (s->o.flags.s.upgrading)
		return false;

	if (!scancode && widget->state.keySelected) {
		if (g_productionStringID == STR_PLACE_IT)
			Client_Send_EnterPlacementMode(&s->o);
		return true;
	}

	if (g_factoryWindowTotal < 0) {
		Structure_InitFactoryItems(s);
		ActionPanel_CalculateOptimalLayout(widget, false, true);
		ActionPanel_ClampFactoryScrollOffset(widget, s);
	}

	int item;

	if (scancode) {
		for (item = 0; item < g_factoryWindowTotal; item++) {
			if (g_factoryWindowItems[item].shortcut == scancode) {
				break;
			}
		}
	}
	else {
		if (ActionPanel_ScrollFactory(widget, s))
			return true;
		else if (!(widget->state.buttonState & 0x44))
			return false;

		int mouseY;
		Mouse_TransformToDiv(widget->div, NULL, &mouseY);

		if (mouseY >= widget->offsetY + ActionPanel_ProductionListHeight(widget))
			return false;

		for (item = 0; item < g_factoryWindowTotal; item++) {
			int x1, y1, x2, y2;

			ActionPanel_ProductionButtonDimensions(widget, s, item, &x1, &y1, &x2, &y2, NULL, NULL);
			if (Mouse_InRegion_Div(widget->div, x1, y1, x2, y2))
				break;
		}
	}

	if (item >= g_factoryWindowTotal) {
		return false;
	}

	/* Upgrade required. */
	if (g_factoryWindowItems[item].available == -1) {
		if (item < g_factoryWindowTotal)
			Audio_PlaySound(EFFECT_ERROR_OCCURRED);

		return false;
	}

	const uint16 clicked_type = g_factoryWindowItems[item].objectType;
	bool action_successful = true;

	bool action_purchase_resume = false;
	bool action_pause_cancel = false;

	if (scancode){
		action_pause_cancel = Input_Test(SCANCODE_LSHIFT);
		action_purchase_resume = !action_pause_cancel;
	}
	else{
		action_purchase_resume = (widget->state.buttonState & 0x04); //lmb
		action_pause_cancel = (widget->state.buttonState & 0x40);    //rmb
	}

	if (action_purchase_resume) {
		switch (g_productionStringID) {
			case STR_PLACE_IT:
				if ((s->objectType == clicked_type) && (s->o.linkedID != 0xFF) && (s->countDown == 0)) {
					Client_Send_EnterPlacementMode(&s->o);
					break;
				}
				/* Fall through. */
			case STR_ON_HOLD:
				if ((s->objectType == clicked_type) && (s->o.linkedID != 0xFF) && s->o.flags.s.onHold) {
					Client_Send_PurchaseResumeItem(&s->o, clicked_type);
					break;
				}
				/* Fall through */
			case STR_BUILD_IT:
			case STR_COMPLETED:
			case STR_D_DONE:
				if (g_factoryWindowItems[item].available > 0) {
					Client_Send_PurchaseResumeItem(&s->o, clicked_type);
				} else {
					action_successful = false;
				}
				break;

			default:
				break;
		}
	} else if (action_pause_cancel) {
		if ((clicked_type < STRUCTURE_MAX) && true /* (s->numQueued[clicked_type] > 0) */) {
			Client_Send_PauseCancelItem(&s->o, clicked_type);
		} else {
			action_successful = false;
		}
	}

	if (!action_successful) {
		Audio_PlaySound(EFFECT_ERROR_OCCURRED);
	}

	return false;
}

static void
ActionPanel_ClickStarportPlus(const Structure *s, int entry)
{
	const FactoryWindowItem *item = &g_factoryWindowItems[entry];

	if ((g_starportAvailable[item->objectType] > 0) && (item->credits <= g_playerHouse->credits)) {
		Client_Send_PurchaseResumeItem(&s->o, item->objectType);
	} else {
		Audio_PlaySound(EFFECT_ERROR_OCCURRED);
	}
}

static void
ActionPanel_ClickStarportMinus(const Structure *s, int entry)
{
	const FactoryWindowItem *item = &g_factoryWindowItems[entry];

	if (g_playerHouse->starportCount[item->objectType] > 0)
		Client_Send_PauseCancelItem(&s->o, item->objectType);
}

bool
ActionPanel_ClickStarport(const Widget *widget, Structure *s, uint16 scancode)
{
	if (scancode == SCANCODE_D) {
		if (!House_StarportQueueEmpty(g_playerHouse))
			Client_Send_SendStarportOrder(&s->o);
		return true;
	}

	if (g_factoryWindowTotal < 0) {
		Structure_InitFactoryItems(s);
		ActionPanel_CalculateOptimalLayout(widget, true, true);
		ActionPanel_ClampFactoryScrollOffset(widget, s);
	}

	bool action_plus;
	bool action_minus;

	if (scancode){
		action_minus = Input_Test(SCANCODE_LSHIFT);
		action_plus = !action_minus;
	}
	else{
		action_plus = (widget->state.buttonState & 0x04);   //lmb
		action_minus = (widget->state.buttonState & 0x40);  //rmb
	}

	int item;

	if (scancode == 0) {
		int x1, y1, x2, y2;

		ActionPanel_SendOrderButtonDimensions(widget, &x1, &y1, &x2, &y2, NULL, NULL);
		if (action_plus && Mouse_InRegion_Div(widget->div, x1, y1, x2, y2)) {
			if (!House_StarportQueueEmpty(g_playerHouse))
				Client_Send_SendStarportOrder(&s->o);
			return true;
		}

		if (ActionPanel_ScrollFactory(widget, s))
			return true;
		else if (!(widget->state.buttonState & 0x44))
			return false;

		int mouseY;
		Mouse_TransformToDiv(widget->div, NULL, &mouseY);

		if (mouseY >= widget->offsetY + ActionPanel_ProductionListHeight(widget))
			return false;

		for (item = 0; item < g_factoryWindowTotal; item++) {
			ActionPanel_ProductionButtonDimensions(widget, s, item, &x1, &y1, &x2, &y2, NULL, NULL);
			if (Mouse_InRegion_Div(widget->div, x1, y1, x2, y2))
				break;
		}
	}
	else {
		for (item = 0; item < g_factoryWindowTotal; item++) {
			if (g_factoryWindowItems[item].shortcut == scancode)
				break;
		}
	}

	if (!(0 <= item && item < g_factoryWindowTotal))
		return false;

	if (action_plus) {
		ActionPanel_ClickStarportPlus(s, item);
	} else if (action_minus) {
		ActionPanel_ClickStarportMinus(s, item);
	}

	return false;
}

bool
ActionPanel_ClickPalace(const Widget *widget, Structure *s, uint16 scancode)
{
	if (scancode != 0) {
		if (scancode == SCANCODE_S) {
			Client_Send_ActivateSuperweapon(&s->o);
			return true;
		}
		return false;
	}

	const bool lmb = (widget->state.buttonState & 0x04);
	int x1, x2, y1, y2;

	g_factoryWindowTotal = 0;

	ActionPanel_ProductionButtonDimensions(widget, s, 0, &x1, &y1, &x2, &y2, NULL, NULL);
	if (lmb && Mouse_InRegion_Div(widget->div, x1, y1, x2, y2)) {
		Client_Send_ActivateSuperweapon(&s->o);
		return true;
	}

	return false;
}

static void
ActionPanel_DrawStructureLayout(enum StructureType s, int x1, int y1)
{
	if (!(s_factory_panel_layout))
		return;

	const StructureInfo *si = &g_table_structureInfo[s];
	const int lw = g_table_structure_layoutSize[si->layout].width;
	const int lh = g_table_structure_layoutSize[si->layout].height;
	const int size = 6;

	x1 += 31;
	y1 += 4;

	if (!(s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG)) {
		x1 += 5;
	}

	/* Use shadow effect for transluscent outline. */
	Shape_Draw(SHAPE_STRUCTURE_LAYOUT_OUTLINE, x1 - 1, y1 - 1, 0, 0x340);

	/* Shift layout to the right. */
	for (int ly = 0; ly < lh; ly++) {
		for (int lx = 3 - lw; lx < 3; lx++) {
			Shape_Draw(SHAPE_STRUCTURE_LAYOUT_BLOCK, x1 + size * lx, y1 + size * ly, 0, 0);
		}
	}
}

/* A button that has nothing to scroll to is grey. */
static void
ActionPanel_DrawScrollButtons(const Widget *widget, Structure *s)
{
	int items_per_screen;

	ActionPanel_ProductionButtonStride(widget, &items_per_screen);
	if (g_factoryWindowTotal <= items_per_screen)
		return;

	for (int i = 0; i < 2; i++) {
		const bool up = (i == 0);
		int x1, y1, x2, y2;

		ActionPanel_ScrollButtonDimensions(widget, up, &x1, &y1, &x2, &y2);

		if (!ActionPanel_CanScroll(widget, s, up ? 1 : -1)) {
			Shape_DrawScale(up ? SHAPE_SAVE_LOAD_SCROLL_UP : SHAPE_SAVE_LOAD_SCROLL_DOWN,
					x1, y1, SCROLL_BUTTON_WIDTH, SCROLL_BUTTON_HEIGHT, 0, 0);
			Prim_FillRect_RGBA(x1, y1, x1 + SCROLL_BUTTON_WIDTH, y1 + SCROLL_BUTTON_HEIGHT, 0x68, 0x68, 0x4C, 0xB0);
		} else if (widget->state.hover1 && Mouse_InRegion_Div(widget->div, x1, y1, x2, y2)) {
			Shape_DrawScale(up ? SHAPE_SAVE_LOAD_SCROLL_UP_PRESSED : SHAPE_SAVE_LOAD_SCROLL_DOWN_PRESSED,
					x1, y1, SCROLL_BUTTON_WIDTH, SCROLL_BUTTON_HEIGHT, 0, 0);
		} else {
			Shape_DrawScale(up ? SHAPE_SAVE_LOAD_SCROLL_UP : SHAPE_SAVE_LOAD_SCROLL_DOWN,
					x1, y1, SCROLL_BUTTON_WIDTH, SCROLL_BUTTON_HEIGHT, 0, 0);
		}
	}
}

static void
ActionPanel_DrawStarportOrder(const Widget *widget)
{

	int x1, y1, x2, y2, w, h;
	int fg;

	ActionPanel_SendOrderButtonDimensions(widget, &x1, &y1, &x2, &y2, &w, &h);

	if (House_StarportQueueEmpty(g_playerHouse)) {
		Prim_FillRect_RGBA(x1, y1, x2, y2, 0x9C, 0x9C, 0xB8, 0XFF);
		Prim_DrawBorder(x1, y1, w, h, 1, true, false, 1);
		fg = 0xE;
	} else {
		const bool buttonDown = (widget->state.hover1 && Mouse_InRegion_Div(widget->div, x1, y1, x2, y2));

		Prim_DrawBorder(x1, y1, w, h, 1, true, true, buttonDown ? 0 : 1);
		fg = 0xF;
	}

	y1 += (h == 10) ? 1 : 2;
	GUI_DrawText_Wrapper("Send Order", x1 + w/2, y1, fg, 0, 0x121);
}

static void
ActionPanel_HighlightRect(enum HouseType houseID, float x1, float y1, float x2, float y2, float thickness)
{
	static int64_t paletteChangeTimer;
	static int paletteColour;
	static int paletteChange = 8;

	unsigned char r, g, b;

	if (paletteChangeTimer <= Timer_GetTicks()) {
		paletteChangeTimer = Timer_GetTicks() + 3;
		paletteColour += paletteChange;
	}

	if (paletteColour < 0 || paletteColour > 63) {
		paletteChange = -paletteChange;
		paletteColour += paletteChange;
	}

	switch (houseID) {
		case HOUSE_HARKONNEN:
			r = 4 * 63;
			g = 4 * paletteColour;
			b = 4 * paletteColour;
			break;

		case HOUSE_ATREIDES:
			r = 4 * paletteColour;
			g = 4 * paletteColour;
			b = 4 * 63;
			break;

		case HOUSE_ORDOS:
			r = 4 * paletteColour;
			g = 4 * 63;
			b = 4 * paletteColour;
			break;

		case HOUSE_FREMEN:
			r = 4 * 63;
			g = 4 * 63 - 2 * paletteColour;
			b = 4 * 63 - 4 * paletteColour;
			break;

		case HOUSE_SARDAUKAR:
			r = 4 * 63;
			g = 4 * 63 - 4 * paletteColour;
			b = 4 * 63 - 1 * paletteColour;
			break;

		case HOUSE_MERCENARY:
			r = 4 * 63;
			g = 4 * 63 - 1 * paletteColour;
			b = 4 * 63 - 4 * paletteColour;
			break;

		default:
			return;
	}

	Prim_Rect_RGBA(x1, y1, x2, y2, r, g, b, 0xFF, thickness);
}

void
ActionPanel_HighlightIcon(enum HouseType houseID, int x1, int y1, bool large_icon)
{
	if (large_icon) {
		ActionPanel_HighlightRect(houseID, x1 + 1.0f, y1 + 0.5f, x1 + 52.0f, y1 + 38.0f, 3.0f);
	} else {
		ActionPanel_HighlightRect(houseID, x1 + 1.0f, y1 + 1.0f, x1 + 31.0f, y1 + 23.0f, 2.0f);
	}
}

/* The size of a structure, as blocks on a grid of 3x3. */
static void
ActionPanel_DrawGridLayout(enum StructureType type, float right, float top)
{
	const StructureInfo *si = &g_table_structureInfo[type];
	const int lw = g_table_structure_layoutSize[si->layout].width;
	const int lh = g_table_structure_layoutSize[si->layout].height;
	const float size = 3.0f;
	const float gap = 0.5f;
	const float left = right - 3 * size - gap;

	Prim_FillRect_RGBA(left, top, right, top + 3 * size + gap, 0x00, 0x00, 0x00, 0xD0);

	for (int ly = 0; ly < 3; ly++) {
		for (int lx = 0; lx < 3; lx++) {
			const bool used = (lx < lw && ly < lh);
			const float x = left + gap + size * lx;
			const float y = top + gap + size * ly;

			if (used) {
				Prim_FillRect_RGBA(x, y, x + size - gap, y + size - gap, 0xFF, 0xF4, 0xC8, 0xFF);
			} else {
				Prim_FillRect_RGBA(x, y, x + size - gap, y + size - gap, 0xE0, 0xDC, 0xC0, 0x28);
			}
		}
	}
}

/* One picture of the list, with everything about it written on it. */
static void
ActionPanel_DrawGridItem(const Structure *s, const FactoryWindowItem *item, int x1, int y1, int w, int h)
{
	const uint16 type = item->objectType;
	const bool is_yard = (s->o.type == STRUCTURE_CONSTRUCTION_YARD);
	const bool is_starport = (s->o.type == STRUCTURE_STARPORT);
	const ObjectInfo *oi = is_yard ? &g_table_structureInfo[type].o : &g_table_unitInfo[type].o;
	const bool no_stock = is_starport && (g_starportAvailable[type] < 0);
	const bool no_upgrade = !is_starport && (item->available < 0);
	const bool dark = no_stock || no_upgrade;
	const bool active = !is_starport && (s->objectType == type) && (g_productionStringID != STR_BUILD_IT);
	const float xcentre = x1 + w / 2.0f;
	const float ycentre = y1 + h / 2.0f - 4.0f;
	const float strip = y1 + h - 6.0f;
	const float textw = w - 3.0f;
	char status[32];
	char text[16];

	if (!Video_DrawPreview(oi->wsa, x1, y1, w, h, dark ? 0.35f : 1.0f)) {
		if (dark) {
			Shape_DrawGreyScale(item->shapeID, x1, y1, w, h, 0, 0);
		} else {
			Shape_DrawScale(item->shapeID, x1, y1, w, h, 0, 0);
		}
	}

	/* What is left to build is dark, from the top down. */
	if (active) {
		float left = 0.0f;

		if (g_productionStringID == STR_D_DONE || g_productionStringID == STR_ON_HOLD) {
			const int timeLeft = oi->buildTime - (s->countDown + 255) / 256;
			const int percentDone = clamp(0, 100 * timeLeft / max(1, oi->buildTime), 100);

			left = 1.0f - percentDone / 100.0f;
			snprintf(status, sizeof(status), "%d%%", percentDone);
		} else {
			snprintf(status, sizeof(status), "%s", String_Get_ByIndex(g_productionStringID));
		}

		if (left > 0.0f)
			Prim_FillRect_RGBA(x1, y1, x1 + w, y1 + left * h, 0x00, 0x00, 0x00, 0x90);
	}

	/* The name. */
	Prim_FillRect_RGBA(x1, strip, x1 + w, y1 + h, 0x00, 0x00, 0x00, 0xA0);
	ActionPanel_DrawGridText(String_Get_ByIndex(oi->stringID_abbrev), xcentre, strip + 1.0f, 0, 0.5f, textw, 0xF);

	/* The price; that of an upgrade is yellow. */
	snprintf(text, sizeof(text), "%d", item->credits);
	ActionPanel_DrawGridText(text, x1 + 1.5f, strip - 6.5f, -1, 0.75f, textw, no_upgrade ? 5 : 0xF);

	/* The keyboard shortcut. */
	snprintf(text, sizeof(text), "%c", GUI_Widget_ScancodeToChar(item->shortcut));
	ActionPanel_DrawGridText(text, x1 + 1.5f, y1 + 1.5f, -1, 0.5f, textw, 5);

	if (is_yard)
		ActionPanel_DrawGridLayout(type, x1 + w - 1.0f, y1 + 1.0f);

	/* How many are ordered. */
	int count = is_starport ? g_playerHouse->starportCount[type] : BuildQueue_Count(&s->queue, type);

	if (count > 0) {
		if (!is_starport && (s->objectType == type) && (s->o.linkedID != 0xFF))
			count++;

		snprintf(text, sizeof(text), "x%d", count);
		ActionPanel_DrawGridText(text, x1 + w - 1.5f, strip - 6.5f, 1, 0.75f, textw, 0xF);
	}

	/* What it is doing. */
	if (no_stock) {
		ActionPanel_DrawGridText("OUT OF", xcentre, ycentre - 5.0f, 0, 0.5f, textw, 6);
		ActionPanel_DrawGridText("STOCK", xcentre, ycentre, 0, 0.5f, textw, 6);
	} else if (no_upgrade) {
		ActionPanel_DrawGridText("UPGRADE", xcentre, ycentre - 5.0f, 0, 0.5f, textw, 6);

		if (s->upgradeTimeLeft >= 100) {
			ActionPanel_DrawGridText("NEEDED", xcentre, ycentre, 0, 0.5f, textw, 6);
		} else {
			snprintf(status, sizeof(status), "%d%%", 100 - s->upgradeTimeLeft);
			ActionPanel_DrawGridText(status, xcentre, ycentre, 0, 0.5f, textw, 6);
		}
	} else if (active) {
		if (g_productionStringID == STR_ON_HOLD) {
			ActionPanel_DrawGridText(status, xcentre, ycentre - 6.0f, 0, 0.75f, textw, 0xF);
			ActionPanel_DrawGridText(String_Get_ByIndex(STR_ON_HOLD), xcentre, ycentre, 0, 0.5f, textw, 0xF);
		} else {
			ActionPanel_DrawGridText(status, xcentre, ycentre - 3.0f, 0, 0.75f, textw, 0xF);
		}
	}

	if (active && g_productionStringID == STR_PLACE_IT) {
		ActionPanel_HighlightRect(g_playerHouseID, x1 + 0.5f, y1 + 0.5f, x1 + w - 0.5f, y1 + h - 0.5f, 1.0f);
	} else if (active) {
		Prim_Rect_RGBA(x1 + 0.25f, y1 + 0.25f, x1 + w - 0.25f, y1 + h - 0.25f, 0xFF, 0xFF, 0xFF, 0xFF, 0.5f);
	} else {
		Prim_Rect_RGBA(x1 + 0.25f, y1 + 0.25f, x1 + w - 0.25f, y1 + h - 0.25f, 0x20, 0x20, 0x18, 0xFF, 0.5f);
	}
}

void
ActionPanel_DrawFactory(const Widget *widget, Structure *s)
{
	if (g_productionStringID == STR_UPGRADINGD_DONE) {
		const int percentDone = 100 - s->upgradeTimeLeft;

		GUI_DrawText_Wrapper(String_Get_ByIndex(STR_UPGRADINGD_DONE),
				widget->offsetX, widget->offsetY + 35 - 19, 0xF, 0, 0x021, percentDone);
		return;
	}

	if (g_factoryWindowTotal < 0) {
		Structure_InitFactoryItems(s);
		ActionPanel_CalculateOptimalLayout(widget, (s->o.type == STRUCTURE_STARPORT), true);
		ActionPanel_ClampFactoryScrollOffset(widget, s);
	}

	const ScreenDiv *div = &g_screenDiv[SCREENDIV_SIDEBAR];
	int height = widget->height;

	if (s_factory_panel_layout & FACTORYPANEL_STARPORT_FLAG)
		height -= SEND_ORDER_BUTTON_MARGIN + g_table_gameWidgetInfo[GAME_WIDGET_REPAIR_UPGRADE].height;

	const int itemlist_height = ActionPanel_ProductionListHeight(widget);

	Prim_DrawBorder(widget->offsetX, widget->offsetY, widget->width, height, 1, false, true, 0);
	Video_SetClippingArea(0, div->scaley * (widget->offsetY + 1), TRUE_DISPLAY_WIDTH, div->scaley * itemlist_height);

	const int xcentre = widget->offsetX + widget->width / 2;

	for (int item = 0; item < g_factoryWindowTotal; item++) {
		const uint16 object_type = g_factoryWindowItems[item].objectType;
		const enum ShapeID shapeID = g_factoryWindowItems[item].shapeID;

		const char *name;
		int x1, y1, w, h;
		int fg = 0xF;

		ActionPanel_ProductionButtonDimensions(widget, s, item, &x1, &y1, NULL, NULL, &w, &h);
		if (y1 > widget->offsetY + itemlist_height)
			break;

		if (y1 < widget->offsetY)
			continue;

		if (s_factory_panel_layout & FACTORYPANEL_GRID_FLAG) {
			ActionPanel_DrawGridItem(s, &g_factoryWindowItems[item], x1, y1, w, h);
			continue;
		}

		if (s->o.type == STRUCTURE_CONSTRUCTION_YARD) {
			name = String_Get_ByIndex(g_table_structureInfo[object_type].o.stringID_abbrev);
		} else {
			name = String_Get_ByIndex(g_table_unitInfo[object_type].o.stringID_abbrev);
		}

		if ((s->o.type == STRUCTURE_STARPORT) && (g_starportAvailable[object_type] < 0)) {
			Shape_DrawGreyScale(shapeID, x1, y1, w, h, 0, 0);
		} else if (g_factoryWindowItems[item].available < 0) {
			Shape_DrawGreyScale(shapeID, x1, y1, w, h, 0, 0);

			/* Draw layout. */
			if (s->o.type == STRUCTURE_CONSTRUCTION_YARD)
				ActionPanel_DrawStructureLayout(object_type, x1, y1);
		} else {
			Shape_DrawScale(shapeID, x1, y1, w, h, 0, 0);

			/* Draw layout. */
			if (s->o.type == STRUCTURE_CONSTRUCTION_YARD)
				ActionPanel_DrawStructureLayout(object_type, x1, y1);
		}

		/* Draw production status. */
		if (s->o.type == STRUCTURE_STARPORT) {
			if ((g_starportAvailable[object_type] < 0) && (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG)) {
				GUI_DrawText_Wrapper("OUT OF", xcentre, y1 +  7, 6, 0, 0x132);
				GUI_DrawText_Wrapper("STOCK",  xcentre, y1 + 18, 6, 0, 0x132);
			}
		} else if (s->objectType == object_type) {
			/* Production icon is 32x24, or stretched up to 52x39. */
			if (g_productionStringID != STR_BUILD_IT) {
				const bool large_icon = (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG);
				float x1f = x1 + (float)w/32.0f;
				float x2f = x1 + w - (float)w/32.0f;
				float y1f, y2f;

				if (g_productionStringID == STR_PLACE_IT)
					ActionPanel_HighlightIcon(g_playerHouseID, x1, y1, large_icon);

				if (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) {
					/* On hold greys out the entire icon, which has 2px borders. */
					if (g_productionStringID == STR_ON_HOLD) {
						y1f = y1 + 2.0f;
						y2f = y1 + 37.0f;
					} else {
						y1f = y1 + 12.0f;
						y2f = y1f + g_fontCurrent->height + 4.0f;
					}
				} else {
					/* On hold greys out the entire icon, which has 1px borders. */
					if (g_productionStringID == STR_ON_HOLD) {
						y1f = y1 + 1.0f;
						y2f = y1 + 23.0f;
					} else {
						/* For long strings, grey strip spans the widget width. */
						if ((g_productionStringID == STR_COMPLETED) || (g_productionStringID == STR_PLACE_IT)) {
							x1f = widget->offsetX + 1.0f;
							x2f = widget->offsetX + widget->width - 1.0f;
						}

						y1f = y1 + 5.0f;
						y2f = y1f + g_fontCurrent->height + 4.0f;
					}
				}

				Prim_FillRect_RGBA(x1f, y1f, x2f, y2f, 0x00, 0x00, 0x00, 0x80);
			}

			if (g_productionStringID == STR_D_DONE || g_productionStringID == STR_ON_HOLD) {
				int buildTime;

				if (s->o.type == STRUCTURE_CONSTRUCTION_YARD) {
					const StructureInfo *si = &g_table_structureInfo[s->objectType];
					buildTime = si->o.buildTime;
				} else {
					const UnitInfo *ui = &g_table_unitInfo[s->objectType];
					buildTime = ui->o.buildTime;
				}

				const int timeLeft = buildTime - (s->countDown + 255) / 256;
				const int percentDone = 100 * timeLeft / buildTime;

				if ((g_productionStringID == STR_D_DONE) || !(s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG)) {
					GUI_DrawText_Wrapper("%d%%", x1 + w / 2, y1 + (h - 10) / 2, fg, 0, 0x121, percentDone);
				} else {
					GUI_DrawText_Wrapper("%d%%", xcentre, y1 + 10, fg, 0, 0x121, percentDone);
					GUI_DrawText_Wrapper(String_Get_ByIndex(STR_ON_HOLD), xcentre, y1 + 18, fg, 0, 0x121);
				}

				Prim_Rect(x1 + 1.0f, y1 + 1.0f, x1 + w - 1.0f, y1 + h - 1.0f, 0xFF, 2.0f);
			} else if (g_productionStringID != STR_BUILD_IT) {
				GUI_DrawText_Wrapper(String_Get_ByIndex(g_productionStringID), widget->offsetX + widget->width / 2, y1 + (h - 10) / 2, fg, 0, 0x121);
			}
		} else if (g_factoryWindowItems[item].available < 0) {
			if (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) {
				const int yupper = y1 + 7;
				const int ylower = y1 + 18;

				GUI_DrawText_Wrapper("UPGRADE", xcentre, yupper, 6, 0, 0x132);

				if (s->upgradeTimeLeft >= 100) {
					GUI_DrawText_Wrapper("NEEDED", xcentre, ylower, 6, 0, 0x132);
				} else {
					GUI_DrawText_Wrapper("%d%%", xcentre, ylower, 6, 0, 0x132, 100 - s->upgradeTimeLeft);
				}
			}

			/* Make upgrade cost yellow to distinguish it from unit cost. */
			fg = 5;
		}

		/* Draw abbreviated name. */
		if (y1 - 8 >= widget->offsetY + 2)
			GUI_DrawText_Wrapper(name, xcentre, y1 - 9, 5, 0, 0x161);

		/* Draw credits. */
		if ((s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) || s->o.type == STRUCTURE_CONSTRUCTION_YARD) {
			GUI_DrawText_Wrapper("%d", x1 + 1, y1 + h - 8, fg, 0, 0x31, g_factoryWindowItems[item].credits);			
		} else if ((s->objectType != object_type) || (g_productionStringID != STR_PLACE_IT)) {
			GUI_DrawText_Wrapper("%d", widget->offsetX + widget->width - 3, y1 + 2, fg, 0, 0x231, g_factoryWindowItems[item].credits);
		}

		/* Draw keyboard shortcut. */
		GUI_DrawText_Wrapper("%c", x1 + 1, y1 + 2, fg, 0, 0x31, GUI_Widget_ScancodeToChar(g_factoryWindowItems[item].shortcut));

		/* Draw build queue count. */
		int count;
		if (s->o.type == STRUCTURE_STARPORT) {
			count = g_playerHouse->starportCount[object_type];
		} else {
			count = BuildQueue_Count(&s->queue, object_type);
		}

		if (count > 0) {
			if ((s->objectType == object_type) && (s->o.linkedID != 0xFF))
				count++;

			if (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) {
				GUI_DrawText_Wrapper("x%d", widget->offsetX + widget->width - 5, y1 + h - 10, 15, 0, 0x232, count);
			} else {
				GUI_DrawText_Wrapper("x%d", widget->offsetX + widget->width - 3, y1 + h - 10, 15, 0, 0x232, count);
			}
		}
	}

	Video_SetClippingArea(0, div->scaley * (widget->offsetY + 1), TRUE_DISPLAY_WIDTH, div->scaley * (widget->height - 2));
	ActionPanel_DrawScrollButtons(widget, s);
	Video_SetClippingArea(0, 0, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);

	if (s->o.type == STRUCTURE_STARPORT)
		ActionPanel_DrawStarportOrder(widget);
}

void
ActionPanel_DrawPalace(const Widget *widget, Structure *s)
{
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_SIDEBAR];
	enum ShapeID shapeID;
	const char *name;
	const char *deploy;
	uint16 type;
	int x, y, w, h;
	int fg = 0xF;
	VARIABLE_NOT_USED(s);

	switch (g_productionStringID) {
		case STR_LAUNCH:
			shapeID = SHAPE_DEATH_HAND;
			name = g_table_unitInfo[UNIT_MISSILE_HOUSE].o.name;
			deploy = String_Get_ByIndex(STR_LAUNCH);
			break;

		case STR_FREMEN:
			shapeID = SHAPE_FREMEN_SQUAD;
			name = String_Get_ByIndex(g_productionStringID);
			deploy = String_Get_ByIndex(STR_DEPLOY);
			break;

		case STR_SABOTEUR:
			type = g_table_houseInfo[g_playerHouseID].superWeapon.saboteur.unit;
			shapeID = g_table_unitInfo[type].o.spriteID;
			name = String_Get_ByIndex(g_productionStringID);
			deploy = String_Get_ByIndex(STR_DEPLOY);
			break;

		default:
			return;
	}

	if (g_factoryWindowTotal != 0) {
		g_factoryWindowTotal = 0;
		ActionPanel_CalculateOptimalLayout(widget, false, true);
	}

	ActionPanel_ProductionButtonDimensions(widget, s, 0, &x, &y, NULL, NULL, &w, &h);
	Prim_DrawBorder(widget->offsetX, widget->offsetY, widget->width, widget->height, 1, false, true, 0);
	Video_SetClippingArea(0, div->scaley * widget->offsetY, TRUE_DISPLAY_WIDTH, div->scaley * (widget->height - 2));

	const int xcentre = widget->offsetX + widget->width / 2;

	if (s_factory_panel_layout & FACTORYPANEL_GRID_FLAG) {
		Video_DrawShapePreview(shapeID, x, y, w, h);
		Prim_FillRect_RGBA(x, y + h - 9, x + w, y + h, 0x00, 0x00, 0x00, 0xA0);
		ActionPanel_DrawGridText(name, xcentre, y + h - 7.5f, 0, 0.75f, w - 4, 0xF);
		ActionPanel_DrawGridText("S", x + 1.5f, y + 1.5f, -1, 0.5f, w, 5);
		ActionPanel_HighlightRect(g_playerHouseID, x + 0.5f, y + 0.5f, x + w - 0.5f, y + h - 0.5f, 1.0f);
		GUI_DrawText_Wrapper(deploy, xcentre, y + h + 2, 0xF, 0, 0x161);
		Video_SetClippingArea(0, 0, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);
		return;
	}

	Shape_DrawScale(shapeID, x, y, w, h, 0, 0);

	/* Draw abbreviated name. */
	if (y - 8 >= widget->offsetY + 2)
		GUI_DrawText_Wrapper(name, xcentre, y - 9, 5, 0, 0x161);

	if (y + h + 1 + 6 < widget->offsetY + widget->height)
		GUI_DrawText_Wrapper(deploy, xcentre, y + h + 1, 0xF, 0, 0x161);

	if (s_factory_panel_layout & FACTORYPANEL_LARGE_ICON_FLAG) {
		GUI_DrawText_Wrapper("%c", x + 1, y + 2, fg, 0, 0x31, 'S');
	} else {
		GUI_DrawText_Wrapper("%c", widget->offsetX + widget->width - 3, y + h - 8, fg, 0, 0x231, 'S');
	}

	Video_SetClippingArea(0, 0, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);
}
