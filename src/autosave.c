/** @file src/autosave.c Saves the game by itself: at the start of a mission, and every few minutes.
 *
 * Auto saves have files of their own next to the player's, _AUTO000.DAT for the
 * start of the mission and _AUTO001 to _AUTO003.DAT for the last three, the
 * newest having the highest number.  They are listed when loading a game, but
 * not when saving one.
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "autosave.h"

#include "common_a5.h"
#include "file.h"
#include "house.h"
#include "mods/skirmish.h"
#include "msglog.h"
#include "net/net.h"
#include "opendune.h"
#include "save.h"
#include "scenario.h"
#include "timer/timer.h"

#define AUTOSAVE_INTERVAL   (5 * 60 * 60)   /* Five minutes, in ticks. */
#define AUTOSAVE_START      (2 * 60)        /* The start of the mission: once the screen has faded in. */
#define AUTOSAVE_TEMP       "_AUTO.TMP"
#define AUTOSAVE_FILES      3

bool g_auto_save = true;

static int64_t s_scenarioStart = -1;
static int64_t s_lastTick = 0;
static int64_t s_nextSave = 0;
static bool s_startSaved = false;

static void
AutoSave_GetPath(char *buf, size_t len, int number)
{
	char filename[16];

	if (number < 0) {
		snprintf(filename, sizeof(filename), "%s", AUTOSAVE_TEMP);
	} else {
		snprintf(filename, sizeof(filename), "_AUTO%03d.DAT", number % 1000);
	}

	File_MakeCompleteFilename(buf, len, SEARCHDIR_PERSONAL_DATA_DIR, filename, false);
}

void
AutoSave_Describe(char *buf, size_t len)
{
	const int minutes = (int)((g_timerGame - g_tickScenarioStart) / (60 * 60));

	if (g_campaign_selected == CAMPAIGNID_SKIRMISH) {
		snprintf(buf, len, "Skirmish, %d min", minutes);
	} else {
		snprintf(buf, len, "%s %d, %d min", g_table_houseInfo[g_playerHouseID].name, g_campaignID + 1, minutes);
	}
}

/* Written to a temporary file first, so that the older ones are only given up
 * for a complete new one.
 */
static bool
AutoSave_Save(bool start)
{
	char desc[51];
	char what[44];
	char from[1024];
	char to[1024];

	AutoSave_Describe(what, sizeof(what));
	if (start) {
		char *comma = strrchr(what, ',');

		if (comma != NULL)
			snprintf(comma, sizeof(what) - (comma - what), ", start");
	}
	snprintf(desc, sizeof(desc), "Auto: %s", what);

	if (!SaveFile(AUTOSAVE_TEMP, desc))
		return false;

	if (!start) {
		/* The oldest goes, the others move down one. */
		for (int i = 1; i < AUTOSAVE_FILES; i++) {
			AutoSave_GetPath(to, sizeof(to), i);
			AutoSave_GetPath(from, sizeof(from), i + 1);

			FILE *fp = fopen(from, "rb");
			if (fp == NULL)
				continue;

			fclose(fp);
			remove(to);
			rename(from, to);
		}
	}

	AutoSave_GetPath(from, sizeof(from), -1);
	AutoSave_GetPath(to, sizeof(to), start ? 0 : AUTOSAVE_FILES);
	remove(to);
	return rename(from, to) == 0;
}

/* To be called between two ticks of the game. */
void
AutoSave_Tick(void)
{
	/* Tests leave the player's saves alone. */
	if (!g_auto_save || g_headless || g_debugScenario
			|| g_host_type != HOSTTYPE_NONE
			|| g_gameMode != GM_NORMAL || g_gameOverlay != GAMEOVERLAY_NONE)
		return;

	const int64_t elapsed = g_timerGame - g_tickScenarioStart;

	/* Another mission, or a game was loaded. */
	if (s_scenarioStart != g_tickScenarioStart || g_timerGame < s_lastTick) {
		s_scenarioStart = g_tickScenarioStart;
		s_startSaved = (elapsed > AUTOSAVE_START);
		s_nextSave = g_timerGame + AUTOSAVE_INTERVAL;
	}
	s_lastTick = g_timerGame;

	bool ok = true;

	if (!s_startSaved && elapsed >= AUTOSAVE_START) {
		s_startSaved = true;
		ok = AutoSave_Save(true);
	} else if (g_timerGame >= s_nextSave) {
		s_nextSave = g_timerGame + AUTOSAVE_INTERVAL;
		ok = AutoSave_Save(false);
		if (ok)
			MsgLog_Add("Game saved automatically.");
	}

	/* The disk is full, say: do not bring it up every few minutes. */
	if (!ok) {
		MsgLog_Add("Auto save failed, and is now off.");
		g_auto_save = false;
	}
}
