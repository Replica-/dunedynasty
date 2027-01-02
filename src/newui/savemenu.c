/** @file src/newui/savemenu.c The saved games, to load one or to save over: tiles with a picture of each.
 *
 * Saved games name themselves: the house, the mission and how long it has been
 * played.  The picture is in the file (chunk DDSP); games from before there
 * were pictures have a tile without one.
 */

#include <assert.h>
#include <allegro5/allegro.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "enum_string.h"
#include "multichar.h"
#include "../os/endian.h"
#include "../os/math.h"
#include "../os/strings.h"

#include "savemenu.h"

#include "scrollbar.h"
#include "../audio/audio.h"
#include "../autosave.h"
#include "../file.h"
#include "../gui/font.h"
#include "../gui/gui.h"
#include "../gui/widget.h"
#include "../input/input.h"
#include "../input/mouse.h"
#include "../load.h"
#include "../msglog.h"
#include "../opendune.h"
#include "../save.h"
#include "../scenario.h"
#include "../shape.h"
#include "../string.h"
#include "../timer/timer.h"
#include "../video/prim.h"
#include "../video/video_a5.h"

static Widget *s_scrollbar;
static int s_last_index;

#define TILE_COLUMNS 3
#define TILE_PICTURE_W 84.0f
#define TILE_PICTURE_H 47.25f

char g_savegameDesc[SAVEMENU_TILES][51];                    /*!< Array of savegame descriptions for the SaveLoad window. */

static char s_tileDate[SAVEMENU_TILES][32];
static char s_tileTime[SAVEMENU_TILES][16];                 /* How long it has been played. */
static bool s_tileAuto[SAVEMENU_TILES];
static bool s_tileNew[SAVEMENU_TILES];
static int s_replaceEntry = -1;     /* Saving: the game that was clicked once, to be replaced on a second click. */

static bool
SaveMenu_IsValidFilename(const ALLEGRO_PATH *path, bool save)
{
	const char *extension = al_get_path_extension(path);
	if (strcasecmp(extension, ".DAT") != 0)
		return false;

	const char *basename = al_get_path_basename(path);
	if (strncasecmp(basename, "_SAVE", 5) != 0
			&& (save || strncasecmp(basename, "_AUTO", 5) != 0))
		return false;

	const char *digit = basename + 5;
	while (*digit != '\0') {
		if (!isdigit(*digit))
			return false;

		digit++;
	}

	return true;
}

/* A saved game, in the list to load from. */
typedef struct SavedGame {
	char filename[32];
	time_t mtime;
} SavedGame;

static int
SaveMenu_NewestFirst(const void *a, const void *b)
{
	const SavedGame *sa = a;
	const SavedGame *sb = b;

	if (sa->mtime != sb->mtime)
		return (sa->mtime < sb->mtime) ? 1 : -1;

	return strcasecmp(sb->filename, sa->filename);
}

static void
SaveMenu_FindSavedGames(bool save, Widget *scrollbar)
{
	char dirname[1024];
	File_MakeCompleteFilename(dirname, sizeof(dirname), SEARCHDIR_PERSONAL_DATA_DIR, "", false);

	WidgetScrollbar *ws = scrollbar->data;
	ws->scrollMax = 0;

	SavedGame *game = NULL;
	int count = 0;

	ALLEGRO_FS_ENTRY *e = al_create_fs_entry(dirname);
	if (e != NULL) {
		if (al_open_directory(e)) {
			ALLEGRO_FS_ENTRY *f = al_read_directory(e);
			while (f != NULL) {
				ALLEGRO_PATH *path = al_create_path(al_get_fs_entry_name(f));

				/* Filename should be _SAVE###.DAT, or _AUTO###.DAT for auto saves. */
				if (SaveMenu_IsValidFilename(path, save)) {
					const char *filename = al_get_path_filename(path);
					SavedGame *more = realloc(game, (count + 1) * sizeof(*game));
					int index = 0;

					if (more != NULL) {
						game = more;
						snprintf(game[count].filename, sizeof(game[count].filename), "%s", filename);
						game[count].mtime = al_get_fs_entry_mtime(f);
						count++;
					}

					sscanf(filename + 5, "%d", &index);
					s_last_index = max(index, s_last_index);
				}

				al_destroy_path(path);
				al_destroy_fs_entry(f);
				f = al_read_directory(e);
			}

			al_close_directory(e);
		}

		al_destroy_fs_entry(e);
	}

	if (count > 1)
		qsort(game, count, sizeof(*game), SaveMenu_NewestFirst);

	for (int i = 0; i < count; i++) {
		ScrollbarItem *si = Scrollbar_AllocItem(scrollbar, SCROLLBAR_ITEM);
		snprintf(si->text, sizeof(si->text), "%s", game[i].filename);
	}

	free(game);

	/* If saving, generate a new name. */
	if (save) {
		ScrollbarItem *si = Scrollbar_AllocItem(scrollbar, SCROLLBAR_ITEM);
		snprintf(si->text, sizeof(si->text), "_SAVE%03d.DAT", s_last_index + 1);
	}

	/* To load: the newest first.  To save: by number, the empty slot on top. */
	if (save)
		Scrollbar_Sort(scrollbar);

	GUI_Widget_Scrollbar_Init(scrollbar, ws->scrollMax, SAVEMENU_TILES, 0);
}

/* "Atreides 5, 12 min" is too long for a tile: the time goes on the picture, and so does "Auto: ". */
static void
SaveMenu_SplitName(int tile)
{
	char *desc = g_savegameDesc[tile];
	const size_t len = strlen(desc);
	char *comma = strrchr(desc, ',');

	if (strncmp(desc, "Auto: ", 6) == 0) {
		s_tileAuto[tile] = true;
		memmove(desc, desc + 6, len - 6 + 1);
		comma = strrchr(desc, ',');
	}

	if (comma != NULL && comma != desc && comma[1] == ' ' && strlen(comma) < 14
			&& (strcmp(comma, ", start") == 0 || (strlen(comma) > 6 && strcmp(comma + strlen(comma) - 4, " min") == 0))) {
		snprintf(s_tileTime[tile], sizeof(s_tileTime[tile]), "%s", comma + 2);
		*comma = '\0';
	}
}

static void
SaveMenu_FillSavegameDesc(bool save, Widget *scrollbar)
{
	WidgetScrollbar *ws = scrollbar->data;
	unsigned char *pixels = malloc(SAVE_PICTURE_SIZE);

	for (int i = 0; i < SAVEMENU_TILES; i++) {
		const int entry = ws->scrollPosition + i;
		char *desc = g_savegameDesc[i];

		*desc = '\0';
		s_tileDate[i][0] = '\0';
		s_tileTime[i][0] = '\0';
		s_tileAuto[i] = false;
		s_tileNew[i] = false;
		VideoA5_SetSaveTile(i, NULL);

		ScrollbarItem *si = Scrollbar_GetItem(scrollbar, entry);
		if (si == NULL)
			continue;

		if (save && entry == 0) {
			AutoSave_Describe(desc, sizeof(g_savegameDesc[i]));
			snprintf(s_tileDate[i], sizeof(s_tileDate[i]), "New save");
			SaveMenu_SplitName(i);
			s_tileNew[i] = true;

			if (pixels != NULL && VideoA5_GetSavePicture(pixels))
				VideoA5_SetSaveTile(i, pixels);
			continue;
		}

		const char *filename = si->text;
		if (!File_Exists_Personal(filename)) continue;

		uint8 fileId = ChunkFile_Open_Personal(filename);
		ChunkFile_Read(fileId, HTOBE32(CC_NAME), desc, 50);
		if (pixels != NULL && ChunkFile_Read(fileId, HTOBE32(CC_DDSP), pixels, SAVE_PICTURE_SIZE) == SAVE_PICTURE_SIZE)
			VideoA5_SetSaveTile(i, pixels);
		ChunkFile_Close(fileId);

		/* It has to have a name, or there would be no tile. */
		if (*desc == '\0')
			snprintf(desc, sizeof(g_savegameDesc[i]), "%.50s", filename);

		char path[1024];
		File_MakeCompleteFilename(path, sizeof(path), SEARCHDIR_PERSONAL_DATA_DIR, filename, false);
		ALLEGRO_FS_ENTRY *f = al_create_fs_entry(path);
		if (f != NULL) {
			const time_t mtime = al_get_fs_entry_mtime(f);
			const struct tm *tm = localtime(&mtime);

			if (tm != NULL)
				strftime(s_tileDate[i], sizeof(s_tileDate[i]), "%d %b %H:%M", tm);
			al_destroy_fs_entry(f);
		}

		if (!save && !Campaign_HasSuperDune2() && Load_IsSuperDune2(filename))
			snprintf(s_tileDate[i], sizeof(s_tileDate[i]), "Needs SD2 files");

		SaveMenu_SplitName(i);
	}

	free(pixels);
}

/* As much of the text as fits. */
static void
SaveMenu_DrawCaption(const char *text, int x, int y, int width, uint8 colour)
{
	char line[51];

	GUI_DrawText_Wrapper(NULL, 0, 0, 0, 0, 0x121);
	snprintf(line, sizeof(line), "%s", text);

	for (size_t len = strlen(line); len > 0 && Font_GetStringWidth(line) > width; len--)
		line[len - 1] = '\0';

	GUI_DrawText_Wrapper("%s", x + width / 2, y, colour, 0, 0x121, line);
}

static void
SaveMenu_DrawTile(Widget *w)
{
	const int tile = w->index - 0x1E;
	const int x = w->offsetX + g_widgetProperties[w->parentID].xBase;
	const int y = w->offsetY + g_widgetProperties[w->parentID].yBase;
	const bool hover = w->state.hover1 || w->state.hover2;
	const WidgetScrollbar *ws = s_scrollbar->data;
	const bool replace = (s_replaceEntry >= 0 && s_replaceEntry == ws->scrollPosition + tile);
	const uint8 colour = (hover || replace) ? 231 : 232;

	Prim_DrawBorder(x, y, w->width, w->height, 1, false, true, w->state.selected ? 0 : 1);

	if (!VideoA5_DrawSaveTile(tile, x + 1, y + 1, TILE_PICTURE_W, TILE_PICTURE_H)) {
		Prim_FillRect_i(x + 1, y + 1, x + 84, y + 47, 12);
		SaveMenu_DrawCaption("No picture", x + 1, y + 20, 84, 232);
	}

	if (s_tileAuto[tile])
		GUI_DrawText_Wrapper("Auto", x + 3, y + 3, 232, 0, 0x21);
	if (s_tileTime[tile][0] != '\0')
		GUI_DrawText_Wrapper("%s", x + 83, y + 40, 232, 0, 0x221, s_tileTime[tile]);

	if (hover || replace)
		Prim_Rect_i(x, y, x + w->width - 1, y + w->height - 1, 231);

	SaveMenu_DrawCaption(g_savegameDesc[tile], x + 1, y + 49, 84, colour);
	SaveMenu_DrawCaption(replace ? "Replace this?" : s_tileDate[tile], x + 1, y + 56, 84, colour);
}

static void
SaveMenu_FreeScrollbar(void)
{
	for (int i = 0; i < SAVEMENU_TILES; i++)
		VideoA5_SetSaveTile(i, NULL);

	Widget *w = s_scrollbar;

	while (w != NULL) {
		Widget *next = w->next;

		if (w == s_scrollbar) {
			GUI_Widget_Free_WithScrollbar(w);
		} else {
			free(w);
		}

		w = next;
	}

	s_scrollbar = NULL;
}

/* The picture for a saved game has to be from before the menu came up. */
void
SaveMenu_KeepPicture(void)
{
	static int64_t s_next = 0;
	const int64_t now = Timer_GetTicks();

	if (g_gameOverlay != GAMEOVERLAY_NONE || (now < s_next && s_next - now <= 60))
		return;

	s_next = now + 60;
	VideoA5_KeepSavePicture();
}

/* A row at a time. */
static void
SaveMenu_Scroll(Widget *scrollbar, int rows)
{
	WidgetScrollbar *ws = scrollbar->data;
	const int position = ws->scrollPosition + rows * TILE_COLUMNS;

	if (position >= 0 && position < ws->scrollMax)
		ws->scrollPosition = position;

	s_replaceEntry = -1;
}

static void
SaveMenu_UpdateArrows(Widget *scrollbar)
{
	WidgetScrollbar *ws = scrollbar->data;
	Widget *w;

	w = &g_table_windowWidgets[7];
	if (ws->scrollPosition > 0) {
		GUI_Widget_MakeVisible(w);
	} else {
		GUI_Widget_MakeInvisible(w);
	}

	w = &g_table_windowWidgets[8];
	if (ws->scrollPosition + ws->scrollPageSize < ws->scrollMax) {
		GUI_Widget_MakeVisible(w);
	} else {
		GUI_Widget_MakeInvisible(w);
	}
}

/* The tiles are drawn here, and the arrows are only there when there is something to scroll. */
static void
SaveMenu_SetupWidgets(Widget *scrollbar)
{
	const WindowDesc *desc = &g_saveLoadWindowDesc;

	for (int i = 0; i < SAVEMENU_TILES; i++) {
		Widget *w = &g_table_windowWidgets[i];

		w->shortcut = 0;
		w->drawParameterNormal.proc   = &SaveMenu_DrawTile;
		w->drawParameterSelected.proc = &SaveMenu_DrawTile;
		w->drawParameterDown.proc     = &SaveMenu_DrawTile;
	}

	WidgetScrollbar *ws = scrollbar->data;
	if (ws->scrollMax > SAVEMENU_TILES && desc->addArrows) {
		Widget *w = &g_table_windowWidgets[7];

		w->offsetX = 11;
		w->offsetY = 151;
		w->drawParameterNormal.sprite   = SHAPE_SAVE_LOAD_SCROLL_UP;
		w->drawParameterSelected.sprite = SHAPE_SAVE_LOAD_SCROLL_UP_PRESSED;
		w->drawParameterDown.sprite     = SHAPE_SAVE_LOAD_SCROLL_UP_PRESSED;
		w->next             = NULL;
		w->parentID         = desc->index;

		GUI_Widget_MakeNormal(w, false);
		GUI_Widget_MakeInvisible(w);

		g_widgetLinkedListTail = GUI_Widget_Link(g_widgetLinkedListTail, w);

		w = &g_table_windowWidgets[8];

		w->offsetX = 39;
		w->offsetY = 151;
		w->drawParameterNormal.sprite   = SHAPE_SAVE_LOAD_SCROLL_DOWN;
		w->drawParameterSelected.sprite = SHAPE_SAVE_LOAD_SCROLL_DOWN_PRESSED;
		w->drawParameterDown.sprite     = SHAPE_SAVE_LOAD_SCROLL_DOWN_PRESSED;
		w->next             = NULL;
		w->parentID         = desc->index;

		GUI_Widget_MakeNormal(w, false);
		GUI_Widget_MakeInvisible(w);

		g_widgetLinkedListTail = GUI_Widget_Link(g_widgetLinkedListTail, w);
	}

	SaveMenu_UpdateArrows(scrollbar);
}

void
SaveMenu_InitSaveLoad(bool save)
{
	WindowDesc *desc = &g_saveLoadWindowDesc;

	s_scrollbar = Scrollbar_Allocate(NULL, 0, 0, 0, 0, false);

	s_last_index = -1;
	s_replaceEntry = -1;
	SaveMenu_FindSavedGames(save, s_scrollbar);
	SaveMenu_FillSavegameDesc(save, s_scrollbar);

	desc->stringID = save ? STR_SELECT_A_POSITION_TO_SAVE_TO : STR_SELECT_A_SAVED_GAME_TO_LOAD;

	GUI_Window_Create(desc);

	SaveMenu_SetupWidgets(s_scrollbar);
}

/* return values:
 * -3: scroll button pressed.
 * -2: game was loaded, or saved.
 * -1: cancel clicked.
 *  0: stay in save/load game loop.
 */
int
SaveMenu_SaveLoad_Click(bool save)
{
	Widget *scrollbar = s_scrollbar;
	Widget *w = g_widgetLinkedListTail;
	uint16 key = GUI_Widget_HandleEvents(w);
	int ret = 0;

	if (key == (0x80 | SCANCODE_MOUSE_ZAXIS)) {
		if ((g_mouseDZ > 0) && (!g_table_windowWidgets[7].flags.invisible)) {
			key = 0x8025;
		} else if ((g_mouseDZ < 0) && (!g_table_windowWidgets[8].flags.invisible)) {
			key = 0x8026;
		}
	}

	if (key & 0x8000) {
		Widget *w2;

		key &= 0x7FFF;
		w2 = GUI_Widget_Get_ByIndex(w, key);

		switch (key) {
			case 0x25: /* Up */
			case 0x26: /* Down */
				SaveMenu_Scroll(scrollbar, (key == 0x25) ? -1 : 1);
				SaveMenu_FillSavegameDesc(save, scrollbar);
				GUI_Window_Create(&g_saveLoadWindowDesc);
				SaveMenu_SetupWidgets(scrollbar);
				GUI_Widget_MakeNormal(w2, false);
				return -3;

			case 0x24: /* Cancel */
				SaveMenu_FreeScrollbar();
				return -1;

			default:
				if (!save) {
					const WidgetScrollbar *ws = scrollbar->data;
					const int entry = ws->scrollPosition + (key - 0x1E);
					const ScrollbarItem *si = Scrollbar_GetItem(scrollbar, entry);

					/* It cannot be played without the files of its missions. */
					if (!Campaign_HasSuperDune2() && Load_IsSuperDune2(si->text)) {
						GUI_Widget_MakeNormal(w2, false);
						return 0;
					}

					LoadFile(si->text);
					SaveMenu_FreeScrollbar();
					Audio_LoadSampleSet(g_table_houseInfo[g_playerHouseID].sampleSet);
					return -2;
				} else {
					const WidgetScrollbar *ws = scrollbar->data;
					const int tile = key - 0x1E;
					const int entry = ws->scrollPosition + tile;
					const ScrollbarItem *si = Scrollbar_GetItem(scrollbar, entry);
					char desc[51];

					GUI_Widget_MakeNormal(w2, false);
					if (si == NULL)
						return 0;

					/* There is no name to type any more, so ask before an older game is lost. */
					if (!s_tileNew[tile] && s_replaceEntry != entry) {
						s_replaceEntry = entry;
						return 0;
					}

					AutoSave_Describe(desc, sizeof(desc));
					if (SaveFile(si->text, desc))
						MsgLog_Add("Game saved.");
					SaveMenu_FreeScrollbar();
					return -2;
				}
		}
	}

	return ret;
}
