/** @file src/string.c String routines. */

#define _XOPEN_SOURCE
#define _XOPEN_SOURCE_EXTENDED

#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include "enum_string.h"
#include "types.h"
#include "os/common.h"
#include "os/math.h"
#include "os/strings.h"
#include "os/endian.h"

#include "string.h"

#include "config.h"
#include "enhancement.h"
#include "file.h"
#include "house.h"
#include "newui/mentat.h"
#include "opendune.h"
#include "replicamode.h"
#include "scenario.h"
#include "table/locale.h"

static char **s_strings = NULL;
static uint16 s_stringsCount = 0;
static char *s_strings_mentat[HOUSE_NEUTRAL][40];

const char * const g_gameSubtitle[] = {
	"The Battle for Arrakis",
	"The Building of A Dynasty",
	"The Building of a Dynasty"
};

static const char * const s_stringDecompress = " etainosrlhcdupmtasio wb rnsdalmh ieorasnrtlc synstcloer dtgesionr ufmsw tep.icae oiadur laeiyodeia otruetoakhlr eiu,.oansrctlaileoiratpeaoip bm";

/**
 * Decompress a string.
 *
 * @param source The compressed string.
 * @param dest The decompressed string.
 * @return The length of decompressed string.
 */
uint16 String_Decompress(const char *source, char *dest)
{
	uint16 count;
	const char *s;

	count = 0;

	for (s = source; *s != '\0'; s++) {
		uint8 c = *s;
		if ((c & 0x80) != 0) {
			c &= 0x7F;
			dest[count++] = s_stringDecompress[c >> 3];
			c = s_stringDecompress[c + 16];
		}
		dest[count++] = c;
	}
	dest[count] = '\0';
	return count;
}

/**
 * Appends ".(ENG|FRE|...)" to the given string.
 *
 * @param name The string to append extension to.
 * @return The new string.
 */
const char *String_GenerateFilename(const char *name)
{
	static char filename[14];

	snprintf(filename, sizeof(filename), "%s.%s",
			name, g_table_languageInfo[g_gameConfig.language].suffix);
	return filename;
}

/**
 * Returns a pointer to the string at given index in current string file.
 *
 * @param stringID The index of the string.
 * @return The pointer to the string.
 */
char *String_Get_ByIndex(uint16 stringID)
{
	if (stringID < 0x8000) {
		assert(stringID < s_stringsCount);
		return s_strings[stringID];
	} else if (stringID == STR_START_GAME) {
		return (char *)"Start Game";
	} else if (stringID == STR_START) {
		return (char *)"Start";
	} else if (stringID == STR_MAIN_MENU) {
		return (char *)"Main Menu";
	} else if (stringID == STR_HOST) {
		return (char *)"Host";
	} else if (stringID == STR_JOIN) {
		return (char *)"Join";
	} else if (stringID == STR_MAP_OPTIONS) {
		return (char *)"Map Options";
	} else if (stringID == STR_APPLY) {
		return (char *)"Apply";
	} else if (stringID == STR_SUPERWEAPON_READY) {
		return (char *)"Palace Super Weapon is ready.";
	} else if (stringID == STR_PATROL) {
		return (char *)"Patrol";
	} else if (stringID == STR_THUMPER) {
		return (char *)"Thumper";
	} else if (stringID == STR_CONCRETE_6) {
		return (char *)"Concrete 6";
	} else if (STR_HOUSE_HARKONNEN <= stringID && stringID <= STR_HOUSE_MERCENARY) {
		const enum HouseType houseID = stringID - STR_HOUSE_HARKONNEN;
		return (char *)g_table_houseInfo[houseID].name;
	} else {
		assert(false);
		return NULL;
	}
}

/* Descriptions of the houses that Dune II does not let the player choose. */
static const char * const s_houseDescription[HOUSE_NEUTRAL] = {
	[HOUSE_FREMEN] = "House Fremen\rThe Fremen are the free people of the deep desert of Arrakis. Hardened by sand and thirst, they ride the great worms, and have waited for generations to drive the strangers from their world.",
	[HOUSE_SARDAUKAR] = "House Sardaukar\rFrom the harsh prison world of Salusa Secundus come the Sardaukar, the elite troops of the Emperor. Merciless and heavily armed, they have never lost a war, and the whole Empire fears them.",
	[HOUSE_MERCENARY] = "House Mercenary\rThe Mercenaries have no world of their own. These soldiers of fortune fight for whoever pays the most, and have come to Arrakis because nothing in the universe is worth more than the spice.",
};

/* What the Sardaukar mentat, Count Hasimir Fenring, says in the Super Dune II campaign, where it was written for Radnor of House Harkonnen. */
static const char * const s_sardaukarStrings[] = {
	[4] = "I am Count Hasimir Fenring, Mentat to the Emperor. I will advise you and your Sardaukar. The Emperor wants this dusty little planet for himself. Build a refinery at the forward base we have given you, and gather 1000 credits for the campaign to come.",
	[5] = "Your success is as I calculated. The Emperor is pleased, and will send you further.",
	[7] = "Build a Windtrap to power your base, then a refinery to harvest the spice. Be advised: our spies report Atreides vermin in the area. Should they dare attack you, do not hesitate to wipe them out.",
	[8] = "The Emperor now orders you into a more dangerous region. The worthless Mercenaries have settled there. Whether you eliminate them or gather 2700 credits in spice is up to you.",
	[9] = "Your victory is a step towards the Emperor's uncontested rule of this planet. The spice you have taken will feed his war machine.",
	[11] = "There are two ways to win this region: gather 2700 credits, or destroy every Mercenary building. Once you have an Outpost, build a Barracks, so that soldiers can guard your harvester. Expect small attacks.",
	[13] = "Congratulations. The Emperor approves of the brutality with which you dispatched those arrogant fanatics. No one steals his spice and lives.",
	[14] = "The fanatics are tough, are they not? They will never stop until all of them are exterminated. Purge the planet of the Fremen, and the Emperor's treasury will repay what you have spent.",
	[15] = "Build a Light Factory early. The Fremen have one of their own, and House Atreides will send them help if you take too long.",
	[19] = "The Fremen have tanks here. Build a Heavy Factory and bring tanks of your own, or you will not get near their base.",
	[23] = "The Mercenary base is ringed with gun turrets. Build a Repair facility and keep your tanks in good order before you attack. Carryalls from a Hi-Tech factory will speed up your harvesting.",
	[24] = "You are to proceed into yet another region crawling with Fremen, and the Emperor expects you to crush this particularly troublesome warband. Be warned: House Atreides has sent its own troops to guard the Fremen base.",
	[27] = "The soldiers you meet here will mostly be Atreides, but it is the buildings that count. Destroy them all and the region is ours. Place Rocket Turrets around your own base.",
	[28] = "House Ordos has hired more Mercenaries to do its dirty work, and this time it has sent its own troops to protect their base. Go back to the front at once. Drive them all out, and show the Ordos that their dubious wealth will not buy them victory!",
	[31] = "Ordos troops and Rocket Turrets guard the Mercenary base. Your enemy can build Ornithopters, so place Rocket Turrets of your own.",
	[32] = "The Emperor allows you to build a Palace, but he expects much in return. The Atreides and the Ordos have agreed on a cease-fire, and that means trouble. Both the Fremen and the Mercenaries have a large base in your next region. The Ordos and even the Harkonnen have a foothold there too. Trust none of them, and destroy every building.",
	[33] = "You have handled the situation excellently, despite the treachery of the Harkonnen, who called themselves our friends and sent their troopers against us. The Emperor will remember it.",
	[35] = "Deal with one base at a time. Your Palace can launch the Death Hand missile. It costs nothing and it will recharge, so use it whenever you can.",
	[36] = "Only one last battle stands between the Emperor and this planet. All five of the others have united against us: Atreides, Ordos, Harkonnen, Fremen and Mercenaries. Each has a base in this region. Destroy every last one. The Emperor is counting on you, and will accept nothing less than complete victory.",
	[39] = "They are all against you, and not one against another. Defend your base well, then take theirs one by one.",
};

/* What the Bene Gesserit says to the Fremen there, where it did not match her picture or the missions. */
static const char * const s_fremenStrings[] = {
	[4] = "Greetings, I am of the Bene Gesserit, and I speak for House Atreides. Together we will purge this planet of the foulness of the other Houses. The High Command wishes you to produce 1000 credits. You may earn credits by building a refinery and harvesting spice.",
	[8] = "Greetings, I am honored to see you again. The High Command now requires that you produce 2700 credits in a new harvesting area. Unfortunately, we have confirmed the presence of a Sardaukar base in this region. If you can destroy it, that will serve us just as well. Good luck!",
	[9] = "Well done! The Emperor's Sardaukar did not expect such resistance. The spice that you collected will help us greatly in our efforts.",
	[11] = "There are two ways to win this region: gather 2700 credits, or destroy every Sardaukar building. Once you have an Outpost, build a Barracks, so that soldiers can guard your harvester.",
	[13] = "Hurrah! Although I prefer defense, a fine offensive against a foe as troublesome as the Mercenaries is a joy to behold. House Atreides thanks you for your efforts!",
	[15] = "Build a Light Factory early. The Mercenaries have one of their own, and more of their troops will arrive if you take too long.",
	[19] = "The Mercenaries have tanks here. You need a Heavy Factory and tanks of your own. House Ordos may send them help.",
	[23] = "Gun turrets guard the Sardaukar base. Build a Repair facility and keep your tanks in good order before you attack. Carryalls from a Hi-Tech factory will speed up your harvesting.",
	[27] = "The Mercenaries have Rocket Turrets around a large base. Place some around your own, and remember that it is their buildings that count. Destroy them all and the region is ours.",
	[31] = "The Sardaukar can build Ornithopters, so place Rocket Turrets around your base. Their own base is guarded by them too.",
	[35] = "Deal with one base at a time. Your Palace can call Fremen warriors from the desert. It costs nothing and it will recharge, so use it whenever you can.",
	[39] = "Four enemies hold this region, and they will not fight each other. Defend your base well, then take theirs one by one.",
};

const char *
String_GetMentatString(enum HouseType houseID, int stringID)
{
	char *str = s_strings_mentat[houseID][stringID];

	if (!g_replicaMode || g_gameConfig.language != LANGUAGE_ENGLISH)
		return str;

	/* The three great houses are described by Dune II. */
	if (stringID == 0 && houseID > HOUSE_ORDOS && houseID < HOUSE_NEUTRAL
			&& str == String_Get_ByIndex(STR_ORDERS_HARKONNEN_0 + 40 * g_table_houseRemap6to3[houseID]))
		return s_houseDescription[houseID];

	/* In Super Dune II, Radnor of House Harkonnen speaks to the Sardaukar. */
	if (houseID == HOUSE_SARDAUKAR && stringID < (int)lengthof(s_sardaukarStrings) && s_sardaukarStrings[stringID] != NULL
			&& Mentat_GetForHouse(houseID) == MENTAT_SARDAUKAR
			&& Campaign_IsSuperDune2(g_campaign_selected))
		return s_sardaukarStrings[stringID];

	if (houseID == HOUSE_FREMEN && stringID < (int)lengthof(s_fremenStrings) && s_fremenStrings[stringID] != NULL
			&& Campaign_IsSuperDune2(g_campaign_selected))
		return s_fremenStrings[stringID];

	return str;
}

/**
 * Translates 0x1B 0xXX occurences into extended ASCII values (0x7F + 0xXX).
 *
 * @param source The untranslated string.
 * @param dest The translated string.
 */
void String_TranslateSpecial(const char *source, char *dest)
{
	if (source == NULL || dest == NULL) return;

	while (*source != '\0') {
		char c = *source++;
		if (c == 0x1B) {
			c = 0x7F + (*source++);
		}
		*dest++ = c;
	}
	*dest = '\0';
}

static bool
String_IsOverridable(int stringID)
{
	if (STR_CARRYALL <= stringID && stringID <= STR_SELECT_YOUR_NEXT_REGION)
		return true;

	if ((stringID == STR_PICK_ANOTHER_HOUSE) ||
	    (stringID == STR_ARE_YOU_SURE_YOU_WISH_TO_PICK_A_NEW_HOUSE))
		return true;

	return false;
}

static void
String_Load(enum SearchDirectory dir, const char *filename, bool compressed, int start, int end)
{
	uint8 *buf;
	uint16 count;
	uint16 i, j;

	buf = File_ReadWholeFile_Ex(dir, String_GenerateFilename(filename));
	count = READ_LE_UINT16(buf) / 2;

	if (end < 0)
		end = start + count - 1;

	if (s_stringsCount < end + 1) {
		s_strings = (char **)realloc(s_strings, (end + 1) * sizeof(char *));
		assert(s_strings != NULL);

		for (i = s_stringsCount; i <= end; i++)
			s_strings[i] = NULL;

		if (s_strings[0] == NULL)
			s_strings[0] = strdup("");

		s_stringsCount = end + 1;
	}

	for (i = 0, j = start; i < count && j <= end; i++) {
		if ((s_strings[j] != NULL) && !String_IsOverridable(j))
			continue;

		const char *src = (const char *)buf + READ_LE_UINT16(buf + i * 2);
		char *dst;
		if (compressed) {
			dst = (char *)calloc(strlen(src) * 2 + 1, sizeof(char));
			String_Decompress(src, dst);
			String_TranslateSpecial(dst, dst);
		} else {
			dst = strdup(src);
		}

		String_Trim(dst);
		if (strlen(dst) == 0) {
			free(dst);
			continue;
		}

		free(s_strings[j]);
		s_strings[j++] = dst;
	}

	free(buf);
}

void
String_ReloadCampaignStrings(void)
{
	String_Load(SEARCHDIR_CAMPAIGN_DIR, "DUNE", false, 1, 339);

	for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
		for (unsigned int i = 0; i < 40; i++) {
			/* Default string. */
			const uint16 stringID
				= STR_ORDERS_HARKONNEN_0
				+ 40 * g_table_houseRemap6to3[houseID] + i;

			char *def = String_Get_ByIndex(stringID);

			if (s_strings_mentat[houseID][i] && s_strings_mentat[houseID][i] != def)
				free(s_strings_mentat[houseID][i]);

			s_strings_mentat[houseID][i] = def;
		}

		if (g_campaign_selected == CAMPAIGNID_DUNE_II)
			continue;

		if (!((g_campaign_list[g_campaign_selected].house[0] == houseID) ||
		      (g_campaign_list[g_campaign_selected].house[1] == houseID) ||
		      (g_campaign_list[g_campaign_selected].house[2] == houseID)))
			continue;

		char filename[10];
		snprintf(filename, sizeof(filename), "TEXT%c.%s",
				g_table_houseInfo[houseID].name[0],
				g_table_languageInfo[g_gameConfig.language].suffix);

		if (!File_Exists_Ex(SEARCHDIR_CAMPAIGN_DIR, filename))
			continue;

		void *buf = File_ReadWholeFile_Ex(SEARCHDIR_CAMPAIGN_DIR, filename);
		uint16 count = min(40, (*(uint16 *)buf / 2));

		for (unsigned int i = 0; i < count; i++) {
			const bool compressed = true;
			const char *src = (const char *)buf + ((const uint16 *)buf)[i];
			char *dst;

			if (strlen(src) <= 1)
				continue;

			if (compressed) {
				dst = (char *)calloc(strlen(src) * 2 + 1, sizeof(char));
				String_Decompress(src, dst);
				String_TranslateSpecial(dst, dst);
			} else {
				dst = strdup(src);
			}

			s_strings_mentat[houseID][i] = dst;
		}

		free(buf);
	}
}

/**
 * Loads the language files in the memory, which is used after that with String_GetXXX_ByIndex().
 */
void String_Init(void)
{
	String_Load(SEARCHDIR_GLOBAL_DATA_DIR, "DUNE",    false,   1, 339);
	String_Load(SEARCHDIR_GLOBAL_DATA_DIR, "MESSAGE", false, 340, 367);
	String_Load(SEARCHDIR_GLOBAL_DATA_DIR, "INTRO",   false, 368, 404);
	String_Load(SEARCHDIR_GLOBAL_DATA_DIR, "TEXTH",   true,  405, 444);
	String_Load(SEARCHDIR_GLOBAL_DATA_DIR, "TEXTA",   true,  445, 484);
	String_Load(SEARCHDIR_GLOBAL_DATA_DIR, "TEXTO",   true,  485, 524);
	String_Load(SEARCHDIR_GLOBAL_DATA_DIR, "PROTECT", true,  525,  -1);

	/* EU version has one more string in DUNE langfile. */
	if (s_strings[STR_LOAD_GAME] == NULL) {
		s_strings[STR_LOAD_GAME] = strdup(s_strings[STR_LOAD_A_GAME]);
	} else {
		const char *str = s_strings[STR_LOAD_GAME];
		while (*str == ' ') str++;

		if (*str == '\0') {
			free(s_strings[STR_LOAD_GAME]);
			s_strings[STR_LOAD_GAME] = strdup(s_strings[STR_LOAD_A_GAME]);
		}
	}

	/* Override the "The Building of a Dynasty" subtitle.  Pick the one that matches the narrator. */
	if ((enhancement_subtitle_override != SUBTITLE_THE_BATTLE_FOR_ARRAKIS) && (g_gameConfig.language == LANGUAGE_ENGLISH)) {
		const char *subtitle1 = g_gameSubtitle[enhancement_subtitle_override];
		char subtitle2[64];

		snprintf(subtitle2, sizeof(subtitle2), "Dune II: %s", subtitle1);

		free(s_strings[STR_THE_BATTLE_FOR_ARRAKIS]);
		s_strings[STR_THE_BATTLE_FOR_ARRAKIS] = strdup(subtitle1);

		free(s_strings[STR_DUNE_II_THE_BATTLE_FOR_ARRAKIS]);
		s_strings[STR_DUNE_II_THE_BATTLE_FOR_ARRAKIS] = strdup(subtitle2);
	}

	if (enhancement_fix_typos && (g_gameConfig.language == LANGUAGE_ENGLISH)) {
		char *str;

		str = s_strings[STR_OLD_SAVE_GAME_FILE_IS_INCOMPATIBLE_WITH_LATEST_VERSION];
		str = strstr(str, "incompatable");
		if (str != NULL)
			str[8] = 'i';

		str = s_strings[STR_ORNITHOPTER];
		str[6] = 'o';

		str = s_strings[STR_WARNING_ORIGINAL_SAVED_GAMES_ARE_INCOMPATIBLE_WITH_THE_NEW_VERSION_THE_BATTLE_WILL_BE_RESTARTED];
		str = strstr(str, "incompatable");
		if (str != NULL)
			str[8] = 'i';

		str = s_strings[STR_HINT_STARPORT];
		if (strncmp(str, "Startport", 9) == 0)
			memmove(str + 4, str + 5, strlen(str + 5) + 1);
	}
}

/**
 * Unloads the language files in the memory.
 */
void String_Uninit(void)
{
	uint16 i;

	for (i = 0; i < s_stringsCount; i++) free(s_strings[i]);
	free(s_strings);
	s_strings = NULL;
}

#if 0
/**
 * Go to the next string.
 * @param ptr Pointer to the current string.
 * @return Pointer to the next string.
 */
uint8 *String_NextString(uint8* ptr)
{
	ptr += *ptr;
	while (*ptr == 0) ptr++;
	return ptr;
}

/**
 * Go to the previous string.
 * @param ptr Pointer to the current string.
 * @return Pointer to the previous string.
 */
uint8 *String_PrevString(uint8 *ptr)
{
	do {
		ptr--;
	} while (*ptr == 0);
	ptr -= *ptr - 1;
	return ptr;
}
#endif

void String_Trim(char *string)
{
	char *s = string + strlen(string) - 1;
	while (s >= string && isspace((uint8)*s)) {
		*s = '\0';
		s--;
	}
}

void
String_GetBool(const char *str, bool *value)
{
	if (str == NULL)
		return;

	const char c = str[0];

	     if (c == '1' || c == 't' || c == 'T' || c == 'y' || c == 'Y') *value = true;
	else if (c == '0' || c == 'f' || c == 'F' || c == 'n' || c == 'N') *value = false;
}
