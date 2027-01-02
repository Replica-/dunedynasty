/* video_a5.c
 *
 * Notes:
 *
 * CPS rendered by opendune on screen 2/3 (once).
 * WSA rendered by opendune on screen 0/1 (every frame).
 * WSA loaded in screen 4/5.
 *
 * This avoids clashes with each other and mentat.
 *
 * The various textures are preserved by Allegro.
 * Other bitmaps (e.g. stored CPS files) are reloaded if necessary.
 */

#include <assert.h>
#include <ctype.h>
#include <math.h>

#ifdef __APPLE__
# include <OpenGL/gl.h>
#else
# ifdef __PANDORA__
#  include <GLES/gl.h>
# else
#  include <GL/gl.h>
# endif /* __PANDORA__ */
#endif /* __APPLE__ */

#include <allegro5/allegro.h>
#ifdef _WIN32
# include <allegro5/allegro_windows.h>
#endif
#include <allegro5/allegro_image.h>
#include <allegro5/allegro_primitives.h>

#ifdef ALLEGRO_WINDOWS
#include <allegro5/allegro_direct3d.h>
#endif

#include <stdio.h>
#include "buildcfg.h"
#include "errorlog.h"
#include "../os/common.h"
#include "../os/math.h"

#include "conquest_a5.h"
#include "pillar_a5.h"
#include "hdr_a5.h"
#include "video_a5.h"

#include "../common_a5.h"
#include "../daynight.h"
#include "../relief.h"
#include "../terrain.h"
#include "../tracks.h"
#include "../config.h"
#include "../enhancement.h"
#include "../file.h"
#include "../gfx.h"
#include "../gui/font.h"
#include "../gui/gui.h"
#include "../hdmodels.h"
#include "../input/input_a5.h"
#include "../input/mouse.h"
#include "../house.h"
#include "../map.h"
#include "../newui/mentat.h"
#include "../newui/strategicmap.h"
#include "../newui/viewport.h"
#include "../opendune.h"
#include "../scenario.h"
#include "../sprites.h"
#include "../structure.h"
#include "../table/widgetinfo.h"
#include "../timer/timer.h"
#include "../tools/coord.h"
#include "../tools/random_xorshift.h"
#include "../wsa.h"

#ifndef MULTIPLE_WINDOW_ICONS
# if (ALLEGRO_VERSION == 5 && ALLEGRO_SUB_VERSION == 0 && ALLEGRO_WIP_VERSION >= 9) || \
     (ALLEGRO_VERSION == 5 && ALLEGRO_SUB_VERSION == 1 && ALLEGRO_WIP_VERSION >= 5)
#  define MULTIPLE_WINDOW_ICONS
# endif
#endif

#include "dune2_16x16.xpm"

#ifdef MULTIPLE_WINDOW_ICONS
#include "dune2_32x32.xpm"
/* #include "dune2_32x32a.xpm" */
#endif

#define OUTPUT_TEXTURES     false
#define ICONID_MAX          512
#define SHAPEID_MAX         640
#define FONTID_MAX          8
#define CURSOR_MAX          6

enum BitmapCopyMode {
	TRANSPARENT_COLOUR_0,
	BLACK_COLOUR_0,
	SKIP_COLOUR_0
};

typedef struct CPSStore {
	struct CPSStore *next;

	char filename[128];
	ALLEGRO_BITMAP *bmp;

	/* gfx/widescreen/<name>.png: the picture carried on to the right, if there is one. */
	ALLEGRO_BITMAP *wide;
	bool wide_loaded;

	/* gfx/hires/<filename>.png: the same picture with more detail, if there is one. */
	ALLEGRO_BITMAP *hires;
	bool hires_loaded;

	/* gfx/hires/<filename>.tall.png: a mentat with a higher screen in the wall. */
	ALLEGRO_BITMAP *tall;
	bool tall_loaded;

	/* gfx/hires/<filename>.parts.png: the moving parts of a mentat that go with it. */
	ALLEGRO_BITMAP *parts;
	bool parts_loaded;
} CPSStore;

typedef struct FadeInAux {
	bool fade_in;   /* false to fade out. */
	int frame;      /* 0 <= frame < height. */

	ALLEGRO_BITMAP *bmp;
	int x, y;
	int width;
	int height;

	/* The repainted conquest map: a region (or 0), or the whole surface. */
	int region;
	enum HouseType houseID;
	bool surface;

	/* Persistent random data. */
	int cols[SCREEN_WIDTH];
	int rows[SCREEN_HEIGHT];
} FadeInAux;

typedef struct IconCoord {
	int sx, sy;
	int sx32, sy32;
	int sx48, sy48;
} IconCoord;

typedef struct IconConnectivity {
	uint16 iconU;
	uint16 iconD;
	uint16 iconL;
	uint16 iconR;
} IconConnectivity;

static const struct CPSSpecialCoord {
	int cx, cy; /* coordinates in cps. */
	int tx, ty; /* coordinates in texture. */
	int w, h;
} cps_special_coord[CPS_SPECIAL_MAX] = {
	{   0,   0,   2,   2, 184, 17 }, /* CPS_MENUBAR_LEFT */
	{  -1,  -1,   2,  22, 320, 17 }, /* CPS_MENUBAR_MIDDLE */
	{ 184,   0, 189,   2, 136, 17 }, /* CPS_MENUBAR_RIGHT */
	{   0,  17,   2,  42,   8, 23 }, /* CPS_STATUSBAR_LEFT */
	{  -1,  -1,  13,  42, 425, 23 }, /* CPS_STATUSBAR_MIDDLE */
	{ 312,  17, 441,  42,   8, 23 }, /* CPS_STATUSBAR_RIGHT */
	{ 240,  40,   2,  68,  80, 17 }, /* CPS_SIDEBAR_TOP */
	{ 240,  63,   2,  88,  16, 52 }, /* CPS_SIDEBAR_MIDDLE */
	{ 240, 115,   2, 162,  80, 85 }, /* CPS_SIDEBAR_BOTTOM */
	{   8,   0, 192,  68, 304, 24 }, /* CPS_CONQUEST_EN */
	{   8,  96, 192, 118, 304, 24 }, /* CPS_CONQUEST_FR */
	{   8, 120, 192, 168, 304, 24 }, /* CPS_CONQUEST_DE */
};

static const uint8 font_palette[][8] = {
	{ 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* No outline. */
	{ 0x00, 0xFF, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* Shadow. */
	{ 0x00, 0xFF, 0x0C, 0x0C, 0x00, 0x00, 0x00, 0x00 }, /* Outline. */
	{ 0x00, 0xFF, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0x00 }, /* Intro. */
};

static const struct {
	int x, y;
} cursor_focus[CURSOR_MAX] = {
	{ 0, 0 }, { 5, 0 }, { 8, 5 }, { 5, 8 }, { 0, 5 }, { 8, 8 }
};

/* OpenGL is the only driver: the Direct3D and software paths are no longer selectable. */
enum GraphicsDriver g_graphics_driver = GRAPHICS_DRIVER_OPENGL;

/* Exposed for prim_a5.c. */
ALLEGRO_COLOR paltoRGB[256];

static ALLEGRO_DISPLAY *display;
static unsigned char paletteRGB[3 * 256];

static CPSStore *s_cps;
static ALLEGRO_BITMAP *scratch; /* temporary bitmap for non-speed-critical images. */
static ALLEGRO_BITMAP *interface_texture; /* cps, wsa, and fonts. */
static ALLEGRO_BITMAP *icon_texture;      /* 16x16 tiles. */
static ALLEGRO_BITMAP *icon_texture32;    /* 32x32 tiles. */
static ALLEGRO_BITMAP *icon_texture48;    /* 48x48 tiles. */
static ALLEGRO_BITMAP *icon_texture_open; /* The same as icon_texture, but buildings have no floor. */
static bool s_icon_open[ICONID_MAX];
static ALLEGRO_BITMAP *shape_texture;     /* in game shapes. */
static ALLEGRO_BITMAP *mentat_texture;    /* XXX - temporary bitmap for mentats. */
static ALLEGRO_BITMAP *region_texture;    /* strategic map shapes. */
static IconCoord s_icon[ICONID_MAX][HOUSE_NEUTRAL];
static ALLEGRO_BITMAP *s_shape[SHAPEID_MAX][HOUSE_NEUTRAL];
static ALLEGRO_BITMAP *s_font[FONTID_MAX][256];
static ALLEGRO_MOUSE_CURSOR *s_cursor[CURSOR_MAX];

static ALLEGRO_BITMAP *s_minimap;

static void VideoA5_UninitPreviews(void);
static int s_minimap_colour[MAP_SIZE_MAX * MAP_SIZE_MAX];

/* OpenGL post-processing (on by default): the finished frame is copied and drawn
 * back through a GLSL fragment shader.  Disable with [graphics] gl_post_fx = false
 * or --no-gl-post.  The shader is read from gfx/post.frag each time the game
 * starts, so it can be edited without rebuilding.
 */
bool g_hardware_effects = true;

bool
VideoA5_HardwareEffectsAvailable(void)
{
	return true;   /* Always OpenGL. */
}

bool
VideoA5_HardwareEffectsActive(void)
{
	return g_hardware_effects && VideoA5_HardwareEffectsAvailable();
}

bool g_gl_post_fx = true;
bool g_gl_post_fx_cli = false;
bool g_gl_post_fx_off_cli = false;

static ALLEGRO_SHADER *s_post_shader = NULL;
static ALLEGRO_BITMAP *s_post_bitmap = NULL;

static const char s_post_default_frag[] =
	"#ifdef GL_ES\n"
	"precision mediump float;\n"
	"#endif\n"
	"uniform sampler2D al_tex;\n"
	"uniform vec2 u_resolution;\n"
	"uniform float u_time;\n"
	"varying vec4 varying_color;\n"
	"varying vec2 varying_texcoord;\n"
	"void main() {\n"
	"	vec4 c = texture2D(al_tex, varying_texcoord) * varying_color;\n"
	"	float scan = 0.94 + 0.06 * sin(varying_texcoord.y * u_resolution.y * 3.14159);\n"
	"	vec2 d = varying_texcoord - 0.5;\n"
	"	float vig = 1.0 - dot(d, d) * 0.5;\n"
	"	gl_FragColor = vec4(c.rgb * scan * vig, c.a);\n"
	"}\n";

static bool take_screenshot = false;

/* The viewport as it was a moment ago, for the picture of a saved game: by the
 * time the game is saved, the menu is in front.
 */
#define NUM_SAVE_TILES 6
static bool s_keepPicture = false;
static ALLEGRO_BITMAP *s_saveCopy = NULL;
static ALLEGRO_BITMAP *s_savePicture = NULL;
static ALLEGRO_BITMAP *s_saveTile[NUM_SAVE_TILES];
static FadeInAux s_fadeInAux;

/* VideoA5_GetNextXY:
 *
 * Returns (x, y) if the sprite will fit into the texture at (x, y).
 * Otherwise, returns (0, y + row_h + 1), where row_h is the maximum
 * height of any sprite in the same row.
 */
static void
VideoA5_GetNextXY(int texture_width, int texture_height,
		int x, int y, int w, int h, int row_h, int *retx, int *rety)
{
	if (x + w - 1 >= texture_width) {
		x = 1;
		y += row_h + 1;
	}

	if (y + h - 1 >= texture_height)
		exit(1);

	*retx = x;
	*rety = y;
}

/* VideoA5_SetBitmapFlags:
 *
 * Assume you create a memory bitmap, then restore back to video bitmap.
 * Keeps old flags around for easy use.
 */
static void
VideoA5_SetBitmapFlags(int flags)
{
	static int old_flags;

	if (flags == ALLEGRO_MEMORY_BITMAP) {
		old_flags = al_get_new_bitmap_flags();
		al_set_new_bitmap_flags((old_flags & ~ALLEGRO_VIDEO_BITMAP) | ALLEGRO_MEMORY_BITMAP);
	} else {
		al_set_new_bitmap_flags(old_flags);
	}
}

static ALLEGRO_BITMAP *
VideoA5_ConvertToVideoBitmap(ALLEGRO_BITMAP *membmp)
{
	assert(!(al_get_new_bitmap_flags() & ALLEGRO_MEMORY_BITMAP));

	ALLEGRO_BITMAP *vidbmp = al_clone_bitmap(membmp);
	al_destroy_bitmap(membmp);
	return vidbmp;
}

static void
VideoA5_ResizeScratchBitmap(int w, int h)
{
	if (scratch == NULL) {
		scratch = al_create_bitmap(w, h);
	} else if ((al_get_bitmap_width(scratch) != w) || (al_get_bitmap_height(scratch) != h)) {
		al_destroy_bitmap(scratch);
		scratch = al_create_bitmap(w, h);
	}
}

static void
VideoA5_ReadPalette(const char *filename)
{
	File_ReadBlockFile(filename, paletteRGB, 3 * 256);
	Video_SetPalette(paletteRGB, 0, 256);

	/* A bit of a hack: make windtrap magic pink black. */
	paltoRGB[WINDTRAP_COLOUR] = al_map_rgb(0x00, 0x00, 0x00);
	paletteRGB[3*WINDTRAP_COLOUR + 0] = 0x00;
	paletteRGB[3*WINDTRAP_COLOUR + 1] = 0x00;
	paletteRGB[3*WINDTRAP_COLOUR + 2] = 0x00;
}

static ALLEGRO_BITMAP *
VideoA5_InitDisplayIcon(char **xpm, int w, int h, int colours)
{
	struct {
		unsigned char r, g, b;
	} map[256];

	ALLEGRO_BITMAP *icon;
	ALLEGRO_LOCKED_REGION *reg;

	icon = al_create_bitmap(w, h);
	if (icon == NULL)
		return NULL;

	for (int ln = 2; ln < 1 + colours; ln++) {
		unsigned char sym;
		unsigned int c;

		sscanf(xpm[ln], "%c c #%x", &sym, &c);

		map[sym].r = (c >> 16);
		map[sym].g = (c >> 8) & 0xFF;
		map[sym].b = c & 0xFF;
	}

	reg = al_lock_bitmap(icon, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

	for (int y = 0; y < h; y++) {
		unsigned char *row = &((unsigned char *)reg->data)[reg->pitch*y];

		for (int x = 0; x < w; x++) {
			const unsigned char c = xpm[1 + colours + y][x];

			if (c == ' ') {
				row[reg->pixel_size*x + 0] = 0x00;
				row[reg->pixel_size*x + 1] = 0x00;
				row[reg->pixel_size*x + 2] = 0x00;
				row[reg->pixel_size*x + 3] = 0x00;
			} else {
				row[reg->pixel_size*x + 0] = map[c].r;
				row[reg->pixel_size*x + 1] = map[c].g;
				row[reg->pixel_size*x + 2] = map[c].b;
				row[reg->pixel_size*x + 3] = 0xFF;
			}
		}
	}

	al_unlock_bitmap(icon);
	return icon;
}

static void
VideoA5_InitWindowIcons(void)
{
	ALLEGRO_BITMAP *icon[2];

	icon[0] = VideoA5_InitDisplayIcon(dune2_16x16_xpm, 16, 16, 32);
	if (icon[0] == NULL)
		return;

#ifdef MULTIPLE_WINDOW_ICONS
	icon[1] = VideoA5_InitDisplayIcon(dune2_32x32_xpm, 32, 32, 23);
	/* icon[1] = VideoA5_InitDisplayIcon(dune2_32x32a.xpm, 32, 32, 13); */

	if (icon[1] != NULL) {
		al_set_display_icons(display, 2, icon);
		al_destroy_bitmap(icon[1]);
		al_destroy_bitmap(icon[0]);
		return;
	}
#endif

	al_set_display_icon(display, icon[0]);
	al_destroy_bitmap(icon[0]);
}

static void
VideoA5_AppendFlag(char *dst, int max, int *pos, const char *str)
{
	const int len = strlen(str);

	if (*pos + len + 1 < max) {
		memmove(dst + *pos, str, len + 1);
		*pos += len;
	}
}

static char *
VideoA5_ReadTextFile(const char *path)
{
	FILE *fp = fopen(path, "rb");
	if (fp == NULL)
		return NULL;

	fseek(fp, 0, SEEK_END);
	const long len = ftell(fp);
	fseek(fp, 0, SEEK_SET);

	char *buf = (len > 0) ? malloc(len + 1) : NULL;
	if (buf != NULL) {
		const size_t n = fread(buf, 1, len, fp);
		buf[n] = '\0';
	}

	fclose(fp);
	return buf;
}

static void
VideoA5_InitPostFX(void)
{
	char path[PATH_MAX];
	char *frag = NULL;

	snprintf(path, sizeof(path), "%s/gfx/post.frag", g_dune_data_dir);
	frag = VideoA5_ReadTextFile(path);

	s_post_shader = al_create_shader(ALLEGRO_SHADER_GLSL);
	if (s_post_shader != NULL
			&& al_attach_shader_source(s_post_shader, ALLEGRO_VERTEX_SHADER,
				al_get_default_shader_source(ALLEGRO_SHADER_GLSL, ALLEGRO_VERTEX_SHADER))
			&& al_attach_shader_source(s_post_shader, ALLEGRO_PIXEL_SHADER,
				(frag != NULL) ? frag : s_post_default_frag)
			&& al_build_shader(s_post_shader)) {
		fprintf(stdout, "OpenGL post-processing: %s\n",
				(frag != NULL) ? path : "built-in shader");
	} else {
		Error("OpenGL post-processing disabled, shader failed to build (%s):\n%s\n",
				(frag != NULL) ? path : "built-in shader",
				(s_post_shader != NULL) ? al_get_shader_log(s_post_shader) : "al_create_shader() failed");

		if (s_post_shader != NULL)
			al_destroy_shader(s_post_shader);

		s_post_shader = NULL;
		g_gl_post_fx = false;
	}

	free(frag);
}

/* Copy the finished frame, then draw it back through the shader. */
static void
VideoA5_PostFX(void)
{
	ALLEGRO_BITMAP *backbuffer = al_get_backbuffer(display);
	const int w = al_get_bitmap_width(backbuffer);
	const int h = al_get_bitmap_height(backbuffer);

	if (s_post_bitmap != NULL
			&& (al_get_bitmap_width(s_post_bitmap) != w || al_get_bitmap_height(s_post_bitmap) != h)) {
		al_destroy_bitmap(s_post_bitmap);
		s_post_bitmap = NULL;
	}

	if (s_post_bitmap == NULL) {
		const int flags = al_get_new_bitmap_flags();
		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_NO_PRESERVE_TEXTURE);
		s_post_bitmap = al_create_bitmap(w, h);
		al_set_new_bitmap_flags(flags);

		if (s_post_bitmap == NULL)
			return;
	}

	int cx, cy, cw, ch;
	int old_op, old_src, old_dst;
	ALLEGRO_TRANSFORM old_transform;

	al_get_clipping_rectangle(&cx, &cy, &cw, &ch);
	al_get_blender(&old_op, &old_src, &old_dst);
	al_copy_transform(&old_transform, al_get_current_transform());

	ALLEGRO_TRANSFORM identity;
	al_identity_transform(&identity);

	al_set_target_bitmap(s_post_bitmap);
	al_use_transform(&identity);
	al_set_clipping_rectangle(0, 0, w, h);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
	al_draw_bitmap(backbuffer, 0, 0, 0);

	al_set_target_backbuffer(display);
	al_use_transform(&identity);
	al_set_clipping_rectangle(0, 0, w, h);

	const float resolution[2] = { (float)w, (float)h };

	al_use_shader(s_post_shader);
	al_set_shader_float_vector("u_resolution", 2, resolution, 1);
	al_set_shader_float("u_time", (float)al_get_time());
	al_draw_bitmap(s_post_bitmap, 0, 0, 0);
	al_use_shader(NULL);

	al_set_blender(old_op, old_src, old_dst);
	al_set_clipping_rectangle(cx, cy, cw, ch);
	al_use_transform(&old_transform);
}

bool
VideoA5_Init(void)
{
#define APPEND_FLAG(FLAG) \
	do { \
		display_flags |= FLAG; \
		VideoA5_AppendFlag(flags_str, sizeof(flags_str), &flags_len, #FLAG" "); \
	} while (false)

	const int w = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int h = g_widgetProperties[WINDOWID_RENDER_TEXTURE].height;
	int display_flags = ALLEGRO_GENERATE_EXPOSE_EVENTS;
	char flags_str[1024];
	int flags_len = 0;

	flags_str[0] = '\0';

	/* Always OpenGL, whatever an old config file says. */
	g_graphics_driver = GRAPHICS_DRIVER_OPENGL;
	APPEND_FLAG(ALLEGRO_OPENGL);

	/* Shaders need the programmable pipeline, which is only requested when
	 * the post-processing is on so the default rendering is unchanged.
	 */
	if (g_gl_post_fx_off_cli)
		g_gl_post_fx = false;
	else if (g_gl_post_fx_cli)
		g_gl_post_fx = true;

	if (g_gl_post_fx && g_graphics_driver == GRAPHICS_DRIVER_OPENGL)
		APPEND_FLAG(ALLEGRO_PROGRAMMABLE_PIPELINE);
	else
		g_gl_post_fx = false;

	if (g_headless) {
		/* No fullscreen, which could not be hidden. */
		g_gameConfig.windowMode = WM_WINDOWED;

		/* Never appear on the screen, not even for the moment before the window is hidden:
		 * a frameless window created far off to the side.
		 */
		al_set_new_window_position(-32000, -32000);
	}

	if (g_gameConfig.windowMode == WM_FULLSCREEN) {
		APPEND_FLAG(ALLEGRO_FULLSCREEN);
	} else if (g_gameConfig.windowMode == WM_FULLSCREEN_WINDOW) {
		APPEND_FLAG(ALLEGRO_FULLSCREEN_WINDOW);
	} else {
		APPEND_FLAG(ALLEGRO_WINDOWED);
		// APPEND_FLAG(ALLEGRO_RESIZABLE); // TODO: make resizable
	}

	if (g_headless)
		display_flags |= ALLEGRO_FRAMELESS;

#ifdef _WIN32
	/* Headless: whatever the user is doing keeps the focus (see below). */
	HWND foreground = g_headless ? GetForegroundWindow() : NULL;

	/* And while the window is made, nothing may take the foreground at all. */
	if (g_headless)
		LockSetForegroundWindow(LSFW_LOCK);
#endif

	al_set_new_display_flags(display_flags);
	al_set_new_display_option(ALLEGRO_VSYNC, 1, ALLEGRO_SUGGEST);
	al_set_new_display_option(ALLEGRO_STENCIL_SIZE, 8, ALLEGRO_SUGGEST);
	display = al_create_display(TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);
	if (display == NULL) {
#ifdef _WIN32
		if (g_headless)
			LockSetForegroundWindow(LSFW_UNLOCK);
#endif

		Error("al_create_display() failed.\n"
				"  Tried %s%dx%d.\n"
				"  Maybe try some different options?\n",
				flags_str, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT);
		return false;
	}

	al_set_window_title(display, DUNE_DYNASTY_STR);

	/* Headless: the game still renders (screenshots work), but nothing shows. */
	if (g_headless) {
#ifdef _WIN32
		ShowWindow(al_get_win_window_handle(display), SW_HIDE);

		/* Making the window took the focus from whatever had it (a game, the
		 * editor).  Give it straight back: this process still may, having just
		 * been given the foreground.
		 */
		LockSetForegroundWindow(LSFW_UNLOCK);
		if (foreground != NULL && IsWindow(foreground))
			SetForegroundWindow(foreground);
#else
		al_set_window_position(display, -32000, -32000);
#endif
	}

	/* al_set_new_bitmap_flags(ALLEGRO_MAG_LINEAR); */
	TRUE_DISPLAY_WIDTH = al_get_display_width(display);
	TRUE_DISPLAY_HEIGHT = al_get_display_height(display);

	VideoA5_SetBitmapFlags(ALLEGRO_MEMORY_BITMAP);
	VideoA5_InitWindowIcons();
	interface_texture = al_create_bitmap(w, h);

	VideoA5_SetBitmapFlags(ALLEGRO_VIDEO_BITMAP);
	shape_texture = al_create_bitmap(w, h);
	region_texture = al_create_bitmap(w, h);

	al_set_new_bitmap_flags(ALLEGRO_NO_PRESERVE_TEXTURE);
	s_minimap = al_create_bitmap(64, 64);

	if (interface_texture == NULL
			|| shape_texture == NULL
			|| region_texture == NULL
			|| s_minimap == NULL) {
		Error("al_create_bitmap() failed.\n");
		return false;
	}

	al_register_event_source(g_a5_input_queue, al_get_display_event_source(display));

	al_init_image_addon();
	al_init_primitives_addon();

	if (g_gl_post_fx)
		VideoA5_InitPostFX();

	/* Flip display in case generating the sprites takes a while. */
	al_flip_display();

	return true;

#undef APPEND_FLAG
}

static void
VideoA5_UninitCPSStore(void)
{
	while (s_cps != NULL) {
		CPSStore *next = s_cps->next;

		al_destroy_bitmap(s_cps->bmp);
		al_destroy_bitmap(s_cps->wide);
		al_destroy_bitmap(s_cps->hires);
		al_destroy_bitmap(s_cps->tall);
		al_destroy_bitmap(s_cps->parts);
		free(s_cps);

		s_cps = next;
	}

	s_fadeInAux.bmp = NULL;
}

void
VideoA5_Uninit(void)
{
	HdrA5_Uninit();
	HDModels_Uninit();

	for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
		for (enum ShapeID shapeID = 0; shapeID < SHAPEID_MAX; shapeID++) {
			if (s_shape[shapeID][houseID] != NULL) {
				if ((houseID + 1 == HOUSE_NEUTRAL) || (s_shape[shapeID][houseID] != s_shape[shapeID][houseID + 1]))
					al_destroy_bitmap(s_shape[shapeID][houseID]);

				s_shape[shapeID][houseID] = NULL;
			}
		}
	}

	for (int fnt = 0; fnt < FONTID_MAX; fnt++) {
		for (int c = 0; c < 256; c++) {
			al_destroy_bitmap(s_font[fnt][c]);
			s_font[fnt][c] = NULL;
		}
	}

	for (int i = 0; i < CURSOR_MAX; i++) {
		al_destroy_mouse_cursor(s_cursor[i]);
		s_cursor[i] = NULL;
	}

	VideoA5_UninitCPSStore();

	al_destroy_bitmap(s_post_bitmap);
	s_post_bitmap = NULL;

	if (s_post_shader != NULL) {
		al_destroy_shader(s_post_shader);
		s_post_shader = NULL;
	}

	al_destroy_bitmap(scratch);
	scratch = NULL;

	VideoA5_UninitPreviews();
	ConquestA5_Uninit();
	PillarA5_Uninit();

	al_destroy_bitmap(s_minimap);
	s_minimap = NULL;

	al_destroy_bitmap(interface_texture);
	interface_texture = NULL;

	Relief_Uninit();
	Terrain_Uninit();
	Tracks_Uninit();
	al_destroy_bitmap(icon_texture);
	al_destroy_bitmap(icon_texture32);
	al_destroy_bitmap(icon_texture48);
	al_destroy_bitmap(icon_texture_open);
	icon_texture = NULL;
	icon_texture32 = NULL;
	icon_texture48 = NULL;
	icon_texture_open = NULL;

	al_destroy_bitmap(shape_texture);
	al_destroy_bitmap(mentat_texture);
	al_destroy_bitmap(region_texture);
	shape_texture = NULL;
	mentat_texture = NULL;
	region_texture = NULL;
}

void
VideoA5_ToggleFullscreen(void)
{
	const int display_flags = al_get_display_flags(display);
	if (display_flags & ALLEGRO_FULLSCREEN)
		return;

	const bool fs = (display_flags & ALLEGRO_FULLSCREEN_WINDOW);
	const ScreenDiv *viewport = &g_screenDiv[SCREENDIV_VIEWPORT];
	const int tilex = Tile_GetPackedX(g_viewportPosition);
	const int tiley = Tile_GetPackedY(g_viewportPosition);
	const int viewport_cx = TILE_SIZE * tilex + g_viewport_scrollOffsetX + viewport->width / 2;
	const int viewport_cy = TILE_SIZE * tiley + g_viewport_scrollOffsetY + viewport->height / 2;

	al_set_display_flag(display, ALLEGRO_FULLSCREEN_WINDOW, !fs);
	TRUE_DISPLAY_WIDTH = al_get_display_width(display);
	TRUE_DISPLAY_HEIGHT = al_get_display_height(display);

	GFX_InitDefaultViewportScales(false);
	al_set_target_backbuffer(display);
	A5_InitTransform(true);
	GameLoop_TweakWidgetDimensions();
	Map_CentreViewport(viewport_cx, viewport_cy);

	/* Free CPS store when we toggle fullscreen mode, important for Direct3D. */
	VideoA5_DisplayFound();
	Timer_IsStarted(TIMER_GAME) ? Video_GrabCursor() : Video_UngrabCursor();
}

void
VideoA5_CaptureScreenshot(void)
{
	take_screenshot = true;
}

void
VideoA5_KeepSavePicture(void)
{
	s_keepPicture = true;
}

static void
VideoA5_CopySavePicture(void)
{
	const ScreenDiv *div = &g_screenDiv[SCREENDIV_VIEWPORT];
	const float want = (float)SAVE_PICTURE_W / SAVE_PICTURE_H;
	float w = div->scalex * div->width, h = div->scaley * div->height;
	float x = div->x, y = div->y;

	/* The middle of it, in the shape of the picture. */
	if (w > h * want) {
		x += (w - h * want) / 2.0f;
		w = h * want;
	} else {
		y += (h - w / want) / 2.0f;
		h = w / want;
	}

	if (s_savePicture == NULL) {
		const int flags = al_get_new_bitmap_flags();

		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR);
		s_savePicture = al_create_bitmap(SAVE_PICTURE_W, SAVE_PICTURE_H);
		al_set_new_bitmap_flags(flags);

		if (s_savePicture == NULL)
			return;
	}

	/* The back buffer can only be copied at its own size: shrink the copy. */
	ALLEGRO_BITMAP *backbuffer = al_get_backbuffer(display);
	const int bw = al_get_bitmap_width(backbuffer);
	const int bh = al_get_bitmap_height(backbuffer);

	if (s_saveCopy != NULL && (al_get_bitmap_width(s_saveCopy) != bw || al_get_bitmap_height(s_saveCopy) != bh)) {
		al_destroy_bitmap(s_saveCopy);
		s_saveCopy = NULL;
	}

	if (s_saveCopy == NULL) {
		const int flags = al_get_new_bitmap_flags();

		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_NO_PRESERVE_TEXTURE | ALLEGRO_MIN_LINEAR);
		s_saveCopy = al_create_bitmap(bw, bh);
		al_set_new_bitmap_flags(flags);

		if (s_saveCopy == NULL)
			return;
	}

	ALLEGRO_STATE state;

	al_store_state(&state, ALLEGRO_STATE_TARGET_BITMAP | ALLEGRO_STATE_BLENDER);
	al_set_target_bitmap(s_saveCopy);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
	al_draw_bitmap(backbuffer, 0, 0, 0);
	al_set_target_bitmap(s_savePicture);
	al_draw_scaled_bitmap(s_saveCopy, x, y, w, h, 0, 0, SAVE_PICTURE_W, SAVE_PICTURE_H, 0);
	al_restore_state(&state);
}

bool
VideoA5_GetSavePicture(unsigned char *pixels)
{
	if (s_savePicture == NULL)
		return false;

	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(s_savePicture, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);

	if (reg == NULL)
		return false;

	for (int y = 0; y < SAVE_PICTURE_H; y++) {
		const unsigned char *row = (const unsigned char *)reg->data + reg->pitch * y;

		for (int x = 0; x < SAVE_PICTURE_W; x++) {
			const unsigned char *c = row + 4 * x;
			const unsigned int v = ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3);

			*pixels++ = v & 0xFF;
			*pixels++ = v >> 8;
		}
	}

	al_unlock_bitmap(s_savePicture);
	return true;
}

void
VideoA5_SetSaveTile(int tile, const unsigned char *pixels)
{
	al_destroy_bitmap(s_saveTile[tile]);
	s_saveTile[tile] = NULL;

	if (pixels == NULL)
		return;

	const int flags = al_get_new_bitmap_flags();

	al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR);
	ALLEGRO_BITMAP *bmp = al_create_bitmap(SAVE_PICTURE_W, SAVE_PICTURE_H);
	al_set_new_bitmap_flags(flags);

	if (bmp == NULL)
		return;

	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(bmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

	if (reg == NULL) {
		al_destroy_bitmap(bmp);
		return;
	}

	for (int y = 0; y < SAVE_PICTURE_H; y++) {
		unsigned char *row = (unsigned char *)reg->data + reg->pitch * y;

		for (int x = 0; x < SAVE_PICTURE_W; x++) {
			const unsigned int v = pixels[0] | (pixels[1] << 8);
			unsigned char *c = row + 4 * x;

			c[0] = ((v >> 11) & 0x1F) * 255 / 31;
			c[1] = ((v >> 5) & 0x3F) * 255 / 63;
			c[2] = (v & 0x1F) * 255 / 31;
			c[3] = 0xFF;
			pixels += 2;
		}
	}

	al_unlock_bitmap(bmp);
	s_saveTile[tile] = bmp;
}

bool
VideoA5_DrawSaveTile(int tile, float x, float y, float w, float h)
{
	if (s_saveTile[tile] == NULL)
		return false;

	al_draw_scaled_bitmap(s_saveTile[tile], 0, 0, SAVE_PICTURE_W, SAVE_PICTURE_H, x, y, w, h, 0);
	return true;
}

static void
VideoA5_CopyBitmap(int src_stride, const unsigned char *raw, ALLEGRO_BITMAP *dest, enum BitmapCopyMode mode)
{
	ALLEGRO_LOCKED_REGION *reg;

	if (mode == SKIP_COLOUR_0) {
		reg = al_lock_bitmap(dest, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READWRITE);
	} else {
		reg = al_lock_bitmap(dest, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);
	}

	if (reg == NULL)
		return;

	const int w = al_get_bitmap_width(dest);
	const int h = al_get_bitmap_height(dest);

	for (int y = 0; y < h; y++) {
		unsigned char *row = &((unsigned char *)reg->data)[reg->pitch*y];

		for (int x = 0; x < w; x++) {
			const unsigned char c = raw[src_stride * y + x];

			if (c == 0) {
				if (mode != SKIP_COLOUR_0) {
					row[reg->pixel_size*x + 0] = 0x00;
					row[reg->pixel_size*x + 1] = 0x00;
					row[reg->pixel_size*x + 2] = 0x00;
					row[reg->pixel_size*x + 3] = (mode == TRANSPARENT_COLOUR_0) ? 0x00 : 0xFF;
				}
			} else {
				row[reg->pixel_size*x + 0] = paletteRGB[3*c + 0];
				row[reg->pixel_size*x + 1] = paletteRGB[3*c + 1];
				row[reg->pixel_size*x + 2] = paletteRGB[3*c + 2];
				row[reg->pixel_size*x + 3] = 0xFF;
			}
		}
	}

	al_unlock_bitmap(dest);
}

static void
VideoA5_CreateWhiteMask(unsigned char *src, ALLEGRO_LOCKED_REGION *reg,
		int src_stride, int sx, int sy, int dx, int dy, int w, int h, int ref)
{
	for (int y = 0; y < h; y++) {
		unsigned char *row = &((unsigned char *)reg->data)[reg->pitch * (dy + y)];

		for (int x = 0; x < w; x++) {
			const unsigned char c = src[src_stride * (sy + y) + (sx + x)];

			if (c == ref) {
				row[reg->pixel_size * (dx + x) + 0] = 0xFF;
				row[reg->pixel_size * (dx + x) + 1] = 0xFF;
				row[reg->pixel_size * (dx + x) + 2] = 0xFF;
				row[reg->pixel_size * (dx + x) + 3] = 0xFF;
			} else {
				row[reg->pixel_size * (dx + x) + 0] = 0x00;
				row[reg->pixel_size * (dx + x) + 1] = 0x00;
				row[reg->pixel_size * (dx + x) + 2] = 0x00;
				row[reg->pixel_size * (dx + x) + 3] = 0x00;
			}
		}
	}
}

static void
VideoA5_CreateWhiteMaskIndexed(unsigned char *buf,
		int stride, int sx, int sy, int dx, int dy, int w, int h, int ref)
{
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			const int src = stride * (sy + y) + (sx + x);
			const int dst = stride * (dy + y) + (dx + x);

			buf[dst] = (buf[src] == ref) ? 0xFF : 0x00;
		}
	}
}

void
VideoA5_Tick(void)
{
	if (s_keepPicture) {
		s_keepPicture = false;
		VideoA5_CopySavePicture();
	}

	if (take_screenshot) {
		struct tm *tm;
		time_t timep;
		char filename[PATH_MAX];
		char filepath[PATH_MAX];

		take_screenshot = false;

		timep = time(NULL);
		tm = localtime(&timep);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
		strftime(filename, sizeof(filename), "screenshot_%Y%m%d_%H%M%S.png", tm);
		snprintf(filepath, sizeof(filepath), "%s/%s", g_personal_data_dir, filename);
#pragma GCC diagnostic pop

		al_save_bitmap(filepath, al_get_backbuffer(display));
		fprintf(stdout, "screenshot: %s\n", filepath);
	}

	/* Draw software mouse cursor for people who have trouble with hardware cursors. */
	if (!g_gameConfig.hardwareCursor && !g_mouseHidden) {
		const int size = (TRUE_DISPLAY_WIDTH >= 640) ? 32 : 16;
		const enum ScreenDivID div = A5_SaveTransform();
		const int x = g_screenDiv[div].scalex * (g_mouseX - cursor_focus[g_cursorSpriteID].x) + g_screenDiv[div].x;
		const int y = g_screenDiv[div].scaley * (g_mouseY - cursor_focus[g_cursorSpriteID].y) + g_screenDiv[div].y;

		A5_UseTransform(SCREENDIV_MAIN);

		al_draw_scaled_bitmap(s_shape[g_cursorSpriteID][HOUSE_HARKONNEN], 0, 0, 16, 16, x, y, size, size, 0);

		A5_UseTransform(div);
	}

	if (s_post_shader != NULL && g_gl_post_fx)
		VideoA5_PostFX();

	if (!HdrA5_Flip(display))
		al_flip_display();
	al_clear_to_color(paltoRGB[0]);
}

/*--------------------------------------------------------------*/

/* The last palette set (6-bit), so the player's house ramp can be
 * recoloured, or restored, independently of what the palette holds.
 */
static uint8 s_srcPalette[3 * 256];
static bool s_srcValid[256];
static int s_customHouseRGB = 0xFF8000;

void
Video_SetCustomHouseColour(int rgb)
{
	s_customHouseRGB = rgb & 0xFFFFFF;
}

int
Video_GetCustomHouseColour(void)
{
	return s_customHouseRGB;
}

/* House ramps are palette entries 0x90 + 16 * house, 7 entries each.  For
 * the player's house, the custom colour is scaled by each entry's
 * brightness relative to the brightest entry of the original ramp.
 */
void
Video_RefreshHouseColours(void)
{
	for (int h = 0; h < HOUSE_NEUTRAL; h++) {
		const int base = 0x90 + 16 * h;
		int lum[7];
		int lum_max = 0;

		for (int k = 0; k < 7; k++) {
			const uint8 *s = &s_srcPalette[3 * (base + k)];
			lum[k] = s[0] * 30 + s[1] * 59 + s[2] * 11;
			if (lum[k] > lum_max)
				lum_max = lum[k];
		}

		const bool custom = (h == (int)g_playerHouseID)
			&& (g_gameConfig.houseColorPalette == HOUSE_COLOUR_CUSTOM)
			&& (lum_max > 0);

		for (int k = 0; k < 7; k++) {
			const int i = base + k;
			if (!s_srcValid[i])
				continue;

			int r, g, b;
			if (custom) {
				r = ((s_customHouseRGB >> 16) & 0xFF) * lum[k] / lum_max;
				g = ((s_customHouseRGB >> 8) & 0xFF) * lum[k] / lum_max;
				b = (s_customHouseRGB & 0xFF) * lum[k] / lum_max;
			} else {
				r = s_srcPalette[3 * i + 0];
				g = s_srcPalette[3 * i + 1];
				b = s_srcPalette[3 * i + 2];
				r = (r << 2) | (r >> 4);
				g = (g << 2) | (g >> 4);
				b = (b << 2) | (b >> 4);
			}

			paltoRGB[i] = al_map_rgb(r, g, b);
			paletteRGB[3 * i + 0] = r;
			paletteRGB[3 * i + 1] = g;
			paletteRGB[3 * i + 2] = b;
		}
	}
}

void
Video_SetPalette(const uint8 *palette, int from, int length)
{
	const uint8 *p = palette;
	assert(from + length <= 256);

	for (int i = from; i < from + length; i++) {
		uint8 r = ((*p++) & 0x3F);
		uint8 g = ((*p++) & 0x3F);
		uint8 b = ((*p++) & 0x3F);

		s_srcPalette[3 * i + 0] = r;
		s_srcPalette[3 * i + 1] = g;
		s_srcPalette[3 * i + 2] = b;
		s_srcValid[i] = true;

		r = (r << 2) | (r >> 4);
		g = (g << 2) | (g >> 4);
		b = (b << 2) | (b >> 4);

		paltoRGB[i] = al_map_rgb(r, g, b);
		paletteRGB[3*i + 0] = r;
		paletteRGB[3*i + 1] = g;
		paletteRGB[3*i + 2] = b;
	}

	Video_RefreshHouseColours();
}

void
Video_SetClippingArea(int x, int y, int w, int h)
{
	al_set_clipping_rectangle(x, y, w, h);
}

void
Video_SetCursor(int spriteID)
{
	assert(spriteID < CURSOR_MAX);

	g_cursorSpriteID = spriteID;
	al_set_mouse_cursor(display, s_cursor[spriteID]);
}

void
Video_ShowCursor(void)
{
	if (g_gameConfig.hardwareCursor)
		al_show_mouse_cursor(display);

	g_mouseHidden = false;
}

void
Video_HideCursor(void)
{
	al_hide_mouse_cursor(display);
	g_mouseHidden = true;
}

void
Video_HideHWCursor(void)
{
	al_hide_mouse_cursor(display);
}

void
Video_WarpCursor(int x, int y)
{
	al_set_mouse_xy(display, x, y);
}

void
Video_GrabCursor(void)
{
	if (Timer_IsStarted(TIMER_GAME))
		al_grab_mouse(display);
}

void
Video_UngrabCursor(void)
{
	if (!Timer_IsStarted(TIMER_GAME))
		al_ungrab_mouse();
}

void
Video_ShadeScreen(int alpha)
{
	const enum ScreenDivID prev_transform = A5_SaveTransform();

	alpha = clamp(0x00, alpha, 0xFF);

	A5_UseTransform(SCREENDIV_MAIN);

	/* All of it: the in-game options leave their own offset and scale behind. */
	ALLEGRO_TRANSFORM previous, identity;
	al_copy_transform(&previous, al_get_current_transform());
	al_identity_transform(&identity);
	al_use_transform(&identity);

	al_draw_filled_rectangle(0.0f, 0.0f, TRUE_DISPLAY_WIDTH, TRUE_DISPLAY_HEIGHT, al_map_rgba(0, 0, 0, alpha));
	al_use_transform(&previous);

	A5_UseTransform(prev_transform);
}

void
Video_HoldBitmapDrawing(bool hold)
{
	al_hold_bitmap_drawing(hold);
}

/*--------------------------------------------------------------*/

#if 0
/* Requires read/write to texture. */
static void
VideoA5_InitDissolve_LockedBitmap(ALLEGRO_BITMAP *src, FadeInAux *aux)
{
	if ((al_get_bitmap_width(src) == aux->width) && (al_get_bitmap_height(src) == aux->height)) {
		al_destroy_bitmap(scratch);
		scratch = al_clone_bitmap(src);
	} else {
		ALLEGRO_BITMAP *old_target = al_get_target_bitmap();
		VideoA5_ResizeScratchBitmap(aux->width, aux->height);

		al_set_target_bitmap(scratch);
		al_draw_bitmap_region(src, aux->x, aux->y, aux->width, aux->height, 0, 0, 0);
		al_set_target_bitmap(old_target);
	}

	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(scratch, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READWRITE);

	for (int y = 0; y < aux->height; y++) {
		unsigned char *row = &((unsigned char *)reg->data)[reg->pitch*y];

		for (int x = 0; x < aux->width; x++) {
			row[reg->pixel_size*x + 3] = aux->fade_in ? 0x00 : 0xFF;
		}
	}

	al_unlock_bitmap(scratch);

	aux->bmp = NULL;
}

static void
VideoA5_DrawDissolve_LockedBitmap(const FadeInAux *aux)
{
	al_draw_bitmap(scratch, aux->x, aux->y, 0);
}

static void
VideoA5_TickDissolve_LockedBitmap(FadeInAux *aux)
{
	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(scratch, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READWRITE);

	int j = aux->frame;
	for (int i = 0; i < aux->width; i++) {
		const int x = aux->cols[i];
		const int y = aux->rows[j];

		if (++j >= aux->height)
			j = 0;

		unsigned char *row = &((unsigned char *)reg->data)[reg->pitch*y];

		if ((row[reg->pixel_size*x + 0] == 0x00) &&
		    (row[reg->pixel_size*x + 1] == 0x00) &&
		    (row[reg->pixel_size*x + 2] == 0x00))
			continue;

		if (aux->fade_in) {
			row[reg->pixel_size*x + 3] = 0xFF;
		} else {
			row[reg->pixel_size*x + 3] = 0x00;
		}
	}

	al_unlock_bitmap(scratch);
}
#endif

/* Draw what is dissolving in or out.  The stencil lets only some of it through. */
static void
VideoA5_DrawDissolveSource(const FadeInAux *aux)
{
	if (aux->region > 0 && ConquestA5_DrawRegion(aux->houseID, aux->region, aux->x, aux->y))
		return;

	if (aux->surface && ConquestA5_DrawLayer(CONQUEST_LAYER_TERRAIN))
		return;

	if ((al_get_bitmap_width(aux->bmp) == aux->width) && (al_get_bitmap_height(aux->bmp) == aux->height)) {
		al_draw_bitmap(aux->bmp, aux->x, aux->y, 0);
	} else {
		al_draw_bitmap_region(aux->bmp, aux->x, aux->y, aux->width, aux->height, aux->x, aux->y, 0);
	}
}

#if 1
/* Requires OpenGL, stencil buffer. */
static void
VideoA5_InitDissolve_GLStencil(ALLEGRO_BITMAP *src, FadeInAux *aux)
{
	glClear(GL_STENCIL_BUFFER_BIT);

	aux->bmp = src;
}

static void
VideoA5_DrawDissolve_GLStencil(const FadeInAux *aux)
{
	if (aux->bmp == NULL)
		return;

	glEnable(GL_STENCIL_TEST);

	if (aux->fade_in) {
		/* Stencil is 1 where we should draw. */
		glStencilFunc(GL_EQUAL, 0x1, 0x1);
	} else {
		/* Stencil is 0 where we should draw. */
		glStencilFunc(GL_NOTEQUAL, 0x1, 0x1);
	}

	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);

	VideoA5_DrawDissolveSource(aux);

	glDisable(GL_STENCIL_TEST);
}

static void
VideoA5_TickDissolve_GLStencil(FadeInAux *aux)
{
	glEnable(GL_STENCIL_TEST);
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
	glStencilFunc(GL_ALWAYS, 0x1, 0x1);
	glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

	/* 2 triangles per x coordinate. */
	ALLEGRO_VERTEX v[6 * SCREEN_WIDTH];
	assert(aux->width < SCREEN_WIDTH);
	memset(v, 0, sizeof(v));

	int count = 0;
	int j = aux->frame;
	for (int i = 0; i < aux->width; i++) {
		const int x = aux->x + aux->cols[i];
		const int y = aux->y + aux->rows[j];
		const bool map = (aux->region > 0 || aux->surface);     /* Wider in a wide window. */
		const float x1 = map ? ConquestA5_MapX(x) : x;
		const float x2 = map ? ConquestA5_MapX(x + 1.00f) : x + 1.00f;
		const float y1 = y;
		const float y2 = y + 1.00f;

		v[count].x = x1; v[count].y = y1; count++;
		v[count].x = x1; v[count].y = y2; count++;
		v[count].x = x2; v[count].y = y1; count++;
		v[count].x = x1; v[count].y = y2; count++;
		v[count].x = x2; v[count].y = y1; count++;
		v[count].x = x2; v[count].y = y2; count++;

		if (++j >= aux->height)
			j = 0;
	}

	al_draw_prim(v, NULL, NULL, 0, 6 * aux->width, ALLEGRO_PRIM_TRIANGLE_LIST);

	glDisable(GL_STENCIL_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}
#endif

#ifdef ALLEGRO_WINDOWS
/* Requires Direct3D, stencil buffer. */
static void
VideoA5_InitDissolve_D3DStencil(ALLEGRO_BITMAP *src, FadeInAux *aux)
{
	LPDIRECT3DDEVICE9 pDevice = al_get_d3d_device(display);

	if (pDevice == NULL) {
		aux->bmp = NULL;
	} else {
		IDirect3DDevice9_Clear(pDevice, 0, NULL, D3DCLEAR_STENCIL, 0, 0, 0);
		aux->bmp = src;
	}
}

static void
VideoA5_DrawDissolve_D3DStencil(const FadeInAux *aux)
{
	if (aux->bmp == NULL)
		return;

	LPDIRECT3DDEVICE9 pDevice = al_get_d3d_device(display);
	if (pDevice == NULL)
		return;

	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILENABLE, TRUE);
	/* ?glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE); */

	if (aux->fade_in) {
		IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFUNC, D3DCMP_EQUAL);
		IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILREF, 1);
		IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILMASK, 1);
	} else {
		IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL);
		IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILREF, 1);
		IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILMASK, 1);
	}

	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);

	VideoA5_DrawDissolveSource(aux);

	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILENABLE, FALSE);
}

static void
VideoA5_TickDissolve_D3DStencil(FadeInAux *aux)
{
	LPDIRECT3DDEVICE9 pDevice = al_get_d3d_device(display);
	if (pDevice == NULL)
		return;

	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILENABLE, TRUE);
	/* glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);

	/* 2 triangles per x coordinate. */
	ALLEGRO_VERTEX v[6 * SCREEN_WIDTH];
	assert(aux->width < SCREEN_WIDTH);
	memset(v, 0, sizeof(v));

	int count = 0;
	int j = aux->frame;
	for (int i = 0; i < aux->width; i++) {
		const int x = aux->x + aux->cols[i];
		const int y = aux->y + aux->rows[j];
		const float x1 = x;
		const float x2 = x + 1.00f;
		const float y1 = y;
		const float y2 = y + 1.00f;

		v[count].x = x1; v[count].y = y1; count++;
		v[count].x = x1; v[count].y = y2; count++;
		v[count].x = x2; v[count].y = y1; count++;
		v[count].x = x1; v[count].y = y2; count++;
		v[count].x = x2; v[count].y = y1; count++;
		v[count].x = x2; v[count].y = y2; count++;

		if (++j >= aux->height)
			j = 0;
	}

	al_draw_prim(v, NULL, NULL, 0, 6 * aux->width, ALLEGRO_PRIM_TRIANGLE_LIST);

	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILENABLE, FALSE);
	/* glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); */
}
#endif

static FadeInAux *
VideoA5_InitFadeInSprite(ALLEGRO_BITMAP *src, int x, int y, int w, int h, bool fade_in)
{
	FadeInAux *aux = &s_fadeInAux;
	assert(w < SCREEN_WIDTH);
	assert(h < SCREEN_HEIGHT);

	for (int i = 0; i < w; i++) {
		aux->cols[i] = i;
	}

	for (int i = 0; i < h; i++) {
		aux->rows[i] = i;
	}

	for (int i = 0; i < w; i++) {
		const int j = Random_Xorshift_Range(0, w - 1);
		const int swap = aux->cols[j];

		aux->cols[j] = aux->cols[i];
		aux->cols[i] = swap;
	}

	for (int i = 0; i < h; i++) {
		const int j = Random_Xorshift_Range(0, h - 1);
		const int swap = aux->rows[j];

		aux->rows[j] = aux->rows[i];
		aux->rows[i] = swap;
	}

	aux->fade_in = fade_in;
	aux->frame = 0;
	aux->x = x;
	aux->y = y;
	aux->width = w;
	aux->height = h;
	aux->region = 0;
	aux->surface = false;

	switch (g_graphics_driver) {
		case GRAPHICS_DRIVER_OPENGL:
			VideoA5_InitDissolve_GLStencil(src, aux);
			break;

#ifdef ALLEGRO_WINDOWS
		case GRAPHICS_DRIVER_DIRECT3D:
			VideoA5_InitDissolve_D3DStencil(src, aux);
			break;
#endif

		default:
			/* VideoA5_InitDissolve_LockedBitmap(src, aux); */
			break;
	}

	return aux;
}

void
Video_DrawFadeIn(const FadeInAux *aux)
{
	switch (g_graphics_driver) {
		case GRAPHICS_DRIVER_OPENGL:
			VideoA5_DrawDissolve_GLStencil(aux);
			break;

#ifdef ALLEGRO_WINDOWS
		case GRAPHICS_DRIVER_DIRECT3D:
			VideoA5_DrawDissolve_D3DStencil(aux);
			break;
#endif

		default:
			/* VideoA5_DrawDissolve_LockedBitmap(aux); */
			break;
	}
}

bool
Video_TickFadeIn(FadeInAux *aux)
{
	if (aux == NULL)
		return true;

	assert(0 <= aux->frame && aux->frame <= aux->height);
	if (aux->frame >= aux->height)
		return true;

	switch (g_graphics_driver) {
		case GRAPHICS_DRIVER_OPENGL:
			VideoA5_TickDissolve_GLStencil(aux);
			break;

#ifdef ALLEGRO_WINDOWS
		case GRAPHICS_DRIVER_DIRECT3D:
			VideoA5_TickDissolve_D3DStencil(aux);
			break;
#endif

		default:
			/* VideoA5_TickDissolve_LockedBitmap(aux); */
			break;
	}

	aux->frame++;
	return false;
}

/*--------------------------------------------------------------*/

static CPSStore *
VideoA5_ExportCPS(enum SearchDirectory dir, const char *filename, unsigned char *buf)
{
	CPSStore *cps = malloc(sizeof(*cps));
	if (cps == NULL)
		return NULL;

	cps->next = NULL;
	cps->wide = NULL;
	cps->wide_loaded = false;
	cps->hires = NULL;
	cps->hires_loaded = false;
	cps->tall = NULL;
	cps->tall_loaded = false;
	cps->parts = NULL;
	cps->parts_loaded = false;
	if (dir == SEARCHDIR_CAMPAIGN_DIR) {
		snprintf(cps->filename, sizeof(cps->filename), "%s%s", g_campaign_list[g_campaign_selected].dir_name, filename);
	} else {
		snprintf(cps->filename, sizeof(cps->filename), "%s", filename);
	}

	cps->bmp = al_create_bitmap(SCREEN_WIDTH, SCREEN_HEIGHT);
	if (cps->bmp == NULL) {
		free(cps);
		return NULL;
	}

	bool use_benepal = false;
	if ((strncmp(filename, "MENTATM.CPS", 11) == 0) ||
	    (strncmp(filename, "MISC", 4) == 0)) {
		use_benepal = true;
	}

	VideoA5_ReadPalette(use_benepal ? "BENE.PAL" : "IBM.PAL");
	memset(buf, 0, SCREEN_WIDTH * SCREEN_HEIGHT);
	/* Dune II has no picture of a Sardaukar mentat, only gfx/hires does: the room is the Harkonnen one. */
	Sprites_LoadImage(dir, strcmp(filename, "MENTATE.CPS") == 0 ? "MENTATH.CPS" : filename, SCREEN_1, NULL);
	VideoA5_CopyBitmap(SCREEN_WIDTH, buf, cps->bmp, BLACK_COLOUR_0);
	VideoA5_ReadPalette("IBM.PAL");

	return cps;
}

static CPSStore *
VideoA5_LoadCPS(enum SearchDirectory dir, const char *filename)
{
	char campname[1024];
	CPSStore *cps;

	if (dir == SEARCHDIR_CAMPAIGN_DIR) {
		snprintf(campname, sizeof(campname), "%s%s", g_campaign_list[g_campaign_selected].dir_name, filename);
	} else {
		snprintf(campname, sizeof(campname), "%s", filename);
	}

	cps = s_cps;
	while (cps != NULL) {
		if (strncmp(cps->filename, campname, sizeof(cps->filename)) == 0)
			return cps;

		cps = cps->next;
	}

	cps = VideoA5_ExportCPS(dir, filename, GFX_Screen_Get_ByIndex(SCREEN_1));
	if (cps == NULL)
		return NULL;

	cps->next = s_cps;
	s_cps = cps;

	return cps;
}

static void
VideoA5_FreeCPS(CPSStore *cps)
{
	al_destroy_bitmap(cps->bmp);
	al_destroy_bitmap(cps->wide);
	al_destroy_bitmap(cps->hires);
	al_destroy_bitmap(cps->tall);
	al_destroy_bitmap(cps->parts);
	free(cps);
}

/* Draw bitmap region, but add a single pixel of padding on along each
 * side for blending purposes.
 *
 * If expand_x or expand_y is true, then take the data from around the
 * source bitmap.  Otherwise, use the edge of the source bitmap.
 */
static void
VideoA5_DrawBitmapRegion_Padded(ALLEGRO_BITMAP *src,
		const struct CPSSpecialCoord *coord, float tx, float ty, bool expand_x, bool expand_y)
{
	float sx = coord->cx;
	float sy = coord->cy;
	float w = coord->w;
	float h = coord->h;

	if (coord->cx < 1) expand_x = false;
	if (coord->cy < 1) expand_y = false;

	if (expand_x) {
		sx -= 1.0f;
		tx -= 1.0f;
		w += 2.0f;
	}

	if (expand_y) {
		sy -= 1.0f;
		ty -= 1.0f;
		h += 2.0f;
	}

	if (!expand_x) {
		al_draw_bitmap_region(src, sx, sy, 1.0f, h, tx - 1.0f, ty, 0);
		al_draw_bitmap_region(src, sx + w - 1.0f, sy, 1.0f, h, tx + w, ty, 0);
	}

	if (!expand_y) {
		al_draw_bitmap_region(src, sx, sy, w, 1.0f, tx, ty - 1.0f, 0);
		al_draw_bitmap_region(src, sx, sy + h - 1.0f, w, 1.0f, tx, ty + h, 0);
	}

	al_draw_bitmap_region(src, sx, sy, w, h, tx, ty, 0);
}

static void
VideoA5_InitCPS(void)
{
	const struct CPSSpecialCoord *coord;
	unsigned char *buf = GFX_Screen_Get_ByIndex(SCREEN_1);

	VideoA5_SetBitmapFlags(ALLEGRO_MEMORY_BITMAP);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);

	CPSStore *cps_screen = VideoA5_ExportCPS(SEARCHDIR_GLOBAL_DATA_DIR, "SCREEN.CPS", buf);
	CPSStore *cps_fame = VideoA5_LoadCPS(SEARCHDIR_GLOBAL_DATA_DIR, "FAME.CPS");
	CPSStore *cps_mapmach = VideoA5_LoadCPS(SEARCHDIR_GLOBAL_DATA_DIR, "MAPMACH.CPS");
	assert(cps_screen != NULL && cps_fame != NULL && cps_mapmach != NULL);

	VideoA5_SetBitmapFlags(ALLEGRO_VIDEO_BITMAP);

	al_set_target_bitmap(interface_texture);

	for (enum CPSID cpsID = CPS_MENUBAR_LEFT; cpsID <= CPS_STATUSBAR_RIGHT; cpsID++) {
		coord = &cps_special_coord[cpsID];

		if (coord->cx < 0 || coord->cy < 0)
			continue;

		VideoA5_DrawBitmapRegion_Padded(cps_screen->bmp, coord, coord->tx, coord->ty, true, true);
	}

	coord = &cps_special_coord[CPS_STATUSBAR_MIDDLE];
	al_draw_bitmap_region(cps_screen->bmp,  8, 17 - 1, 304, coord->h + 1, coord->tx - 1, coord->ty - 1, 0);
	al_draw_bitmap_region(cps_screen->bmp, 55, 17 - 1, 123, coord->h + 1, coord->tx + 303, coord->ty - 1, 0);
	al_draw_filled_rectangle(coord->tx - 1.0f, coord->ty + coord->h, coord->tx + coord->w + 1.5f, coord->ty + coord->h + 1.0f, al_map_rgb(0, 0, 0));

	coord = &cps_special_coord[CPS_STATUSBAR_RIGHT];
	al_draw_filled_rectangle(coord->tx - 1.0f, coord->ty + coord->h, coord->tx + coord->w + 1.5f, coord->ty + coord->h + 1.0f, al_map_rgb(0, 0, 0));

	for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
		Sprites_LoadImage(SEARCHDIR_GLOBAL_DATA_DIR, "SCREEN.CPS", SCREEN_1, NULL);
		GUI_Palette_CreateRemap(houseID);
		GUI_Palette_RemapScreen(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_1, g_remap);
		VideoA5_CopyBitmap(SCREEN_WIDTH, buf, cps_screen->bmp, TRANSPARENT_COLOUR_0);

		coord = &cps_special_coord[CPS_SIDEBAR_TOP];
		VideoA5_DrawBitmapRegion_Padded(cps_screen->bmp, coord, coord->tx + 17 * houseID, coord->ty + 4 * houseID, true, false);

		coord = &cps_special_coord[CPS_SIDEBAR_MIDDLE];
		VideoA5_DrawBitmapRegion_Padded(cps_screen->bmp, coord, coord->tx + 17 * houseID, coord->ty + 4 * houseID, true, true);

		coord = &cps_special_coord[CPS_SIDEBAR_BOTTOM];
		VideoA5_DrawBitmapRegion_Padded(cps_screen->bmp, coord, coord->tx + 17 * houseID, coord->ty + 23 * houseID, true, true);
	}

	coord = &cps_special_coord[CPS_MENUBAR_MIDDLE];
	al_draw_bitmap_region(cps_fame->bmp, 134, 37, 111, coord->h + 2, coord->tx - 1, coord->ty - 1, 0);
	al_draw_bitmap_region(cps_mapmach->bmp, 55, 183, 211, coord->h, coord->tx + 110, coord->ty - 1, 0);
	al_draw_bitmap_region(cps_mapmach->bmp, 55, 198, 211, 2, coord->tx + 110, coord->ty - 1 + coord->h, ALLEGRO_FLIP_VERTICAL);

	coord = &cps_special_coord[CPS_CONQUEST_EN];
	assert(coord->tx == cps_special_coord[CPS_CONQUEST_FR].tx);
	assert(coord->tx == cps_special_coord[CPS_CONQUEST_DE].tx);
	VideoA5_DrawBitmapRegion_Padded(cps_mapmach->bmp, &cps_special_coord[CPS_CONQUEST_EN], coord->tx, cps_special_coord[CPS_CONQUEST_EN].ty, true, false);
	VideoA5_DrawBitmapRegion_Padded(cps_mapmach->bmp, &cps_special_coord[CPS_CONQUEST_FR], coord->tx, cps_special_coord[CPS_CONQUEST_FR].ty, false, false);
	VideoA5_DrawBitmapRegion_Padded(cps_mapmach->bmp, &cps_special_coord[CPS_CONQUEST_DE], coord->tx, cps_special_coord[CPS_CONQUEST_DE].ty, false, false);

	Sprites_LoadImage(SEARCHDIR_GLOBAL_DATA_DIR, "MAPMACH.CPS", SCREEN_1, NULL);
	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(interface_texture, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READWRITE);
	VideoA5_CreateWhiteMask(buf, reg, SCREEN_WIDTH, coord->cx, cps_special_coord[CPS_CONQUEST_EN].cy, coord->tx, cps_special_coord[CPS_CONQUEST_EN].ty + 30, coord->w, 20, CONQUEST_COLOUR);
	VideoA5_CreateWhiteMask(buf, reg, SCREEN_WIDTH, coord->cx, cps_special_coord[CPS_CONQUEST_FR].cy, coord->tx, cps_special_coord[CPS_CONQUEST_FR].ty + 30, coord->w, 20, CONQUEST_COLOUR);
	VideoA5_CreateWhiteMask(buf, reg, SCREEN_WIDTH, coord->cx, cps_special_coord[CPS_CONQUEST_DE].cy, coord->tx, cps_special_coord[CPS_CONQUEST_DE].ty + 30, coord->w, 20, CONQUEST_COLOUR);
	al_unlock_bitmap(interface_texture);

	/* Create cps_special_texture, free cps_screen, and convert cps_fame, cps_mapmach to video bitmaps. */
	VideoA5_FreeCPS(cps_screen);
	cps_fame->bmp = VideoA5_ConvertToVideoBitmap(cps_fame->bmp);
	cps_mapmach->bmp = VideoA5_ConvertToVideoBitmap(cps_mapmach->bmp);
}

/* The more detailed version of a picture, or NULL.  Only Dune II's own pictures have one,
 * as a campaign's picture of the same name may be different.
 */
static ALLEGRO_BITMAP *
VideoA5_LoadHires(const CPSStore *cps, const char *ext)
{
	if (strchr(cps->filename, '/') != NULL)
		return NULL;

	char path[PATH_MAX];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(path, sizeof(path), "%s/gfx/hires/%s%s", g_dune_data_dir, cps->filename, ext);
#pragma GCC diagnostic pop

	if (!al_filename_exists(path))
		return NULL;

	/* It is drawn at about its own size or smaller. */
	const int flags = al_get_new_bitmap_flags();
	al_set_new_bitmap_flags(flags | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
	ALLEGRO_BITMAP *bmp = al_load_bitmap(path);
	al_set_new_bitmap_flags(flags);

	return bmp;
}

static ALLEGRO_BITMAP *
VideoA5_GetHiresPicture(CPSStore *cps)
{
	if (!cps->hires_loaded) {
		cps->hires_loaded = true;
		cps->hires = VideoA5_LoadHires(cps, ".png");
	}

	return cps->hires;
}

/* Draw one of the 15 moving parts of a mentat (eyes, mouth, shoulder, hands) from the more
 * detailed picture.  They are below each other in there, one unit apart, in the units of
 * the original picture.  Returns false if there is no such picture.
 */
bool
VideoA5_DrawMentatPart(const char *filename, enum MentatID mentatID, int part, int x, int y)
{
	CPSStore *cps = VideoA5_LoadCPS(SEARCHDIR_GLOBAL_DATA_DIR, filename);

	if (cps == NULL || VideoA5_GetHiresPicture(cps) == NULL)
		return false;

	if (!cps->parts_loaded) {
		cps->parts_loaded = true;
		cps->parts = VideoA5_LoadHires(cps, ".parts.png");
	}

	if (cps->parts == NULL)
		return false;

	int width = 1, height = 0, top = 0;
	int w, h;

	for (int i = 0; i < 15; i++) {
		if (i == part)
			top = height;

		Mentat_GetPartSize(mentatID, i, &w, &h);
		width = max(width, w);
		height += h + 1;
	}

	const float zx = (float)al_get_bitmap_width(cps->parts) / width;
	const float zy = (float)al_get_bitmap_height(cps->parts) / height;
	Mentat_GetPartSize(mentatID, part, &w, &h);

	al_draw_scaled_bitmap(cps->parts, 0, zy * top, zx * w, zy * h, x, y, w, h, 0);
	return true;
}

/* What the mentat hides of the lower edge of a higher screen, drawn after its contents. */
void
VideoA5_DrawMentatFront(const char *filename)
{
	CPSStore *cps = VideoA5_LoadCPS(SEARCHDIR_GLOBAL_DATA_DIR, filename);

	if (cps == NULL || cps->tall == NULL || VideoA5_GetMentatScreenTop() == 48)
		return;

	const float x = 126.0f, y = 158.0f, w = 50.0f, h = 10.0f;
	const float zy = al_get_bitmap_height(cps->tall) / 200.0f;
	const float zx = zy / 1.2f;

	al_draw_scaled_bitmap(cps->tall, zx * x, zy * y, zx * w, zy * h, x, y, w, h, 0);
}

void
VideoA5_DrawCPS(enum SearchDirectory dir, const char *filename)
{
	CPSStore *cps = VideoA5_LoadCPS(dir, filename);

	if (cps == NULL)
		return;

	ALLEGRO_BITMAP *hires = VideoA5_GetHiresPicture(cps);

	if (hires != NULL) {
		al_draw_scaled_bitmap(hires, 0, 0, al_get_bitmap_width(hires), al_get_bitmap_height(hires),
				0, 0, al_get_bitmap_width(cps->bmp), al_get_bitmap_height(cps->bmp), 0);
	} else {
		al_draw_bitmap(cps->bmp, 0, 0, 0);
	}
}

/* The mentat screens show a TV in a beveled frame, which the picture cuts off
 * at its right edge.  These are the pixel positions in the picture of the
 * light line around the screen, and the thickness of the frame beyond it.
 */
#define MENTAT_FRAME_RIGHT      312
#define MENTAT_FRAME_TOP        47
#define MENTAT_FRAME_BOTTOM     160
#define MENTAT_FRAME_THICKNESS  24
#define MENTAT_FRAME_CUT        280     /* Where the frame is lengthened. */
#define MENTAT_TALL_EXTRA_WIDTH 28      /* From here on the screen is higher, too. */
#define MENTAT_EXTRA_WIDTH_MAX  54      /* Makes the 184x112 screen 16:9, as the pixels are higher than wide. */

static struct {
	ALLEGRO_BITMAP *src;
	ALLEGRO_BITMAP *overlay;
} s_mentatFrame[8];

/* Build the missing right side of the frame, from the picture itself: the
 * layers of the frame are the same all the way round, so the rows of the top
 * bar (and of the bottom bar, for the bottom corner) are turned into columns
 * for the right bar, and meet the other bars in mitred corners.  It is made
 * once, at load time.  Returns NULL if the picture is not laid out like the
 * Dune II mentat screens (e.g. a custom campaign's).
 */
static ALLEGRO_BITMAP *
VideoA5_MakeMentatFrame(ALLEGRO_BITMAP *src)
{
	const int top = MENTAT_FRAME_TOP - MENTAT_FRAME_THICKNESS;       /* Outermost row of the top bar. */
	const int rows = MENTAT_FRAME_THICKNESS * 2 + (MENTAT_FRAME_BOTTOM - MENTAT_FRAME_TOP) + 1;
	const int x0 = MENTAT_FRAME_RIGHT + 1;                           /* First column beyond the screen. */

	if (al_get_bitmap_width(src) != 320 || al_get_bitmap_height(src) != 200)
		return NULL;

	ALLEGRO_LOCKED_REGION *in = al_lock_bitmap(src, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);
	if (in == NULL)
		return NULL;

#define SRC_PIXEL(x, y) (&((const unsigned char *)in->data)[in->pitch * (y) + in->pixel_size * (x)])

	/* The light line around the screen, with the medium layer beyond it. */
	const bool valid
		= SRC_PIXEL(MENTAT_FRAME_RIGHT, 100)[0] > 80
		&& SRC_PIXEL(MENTAT_FRAME_RIGHT + 1, 100)[0] > 10 && SRC_PIXEL(MENTAT_FRAME_RIGHT + 1, 100)[0] < 100
		&& SRC_PIXEL(MENTAT_FRAME_RIGHT - 1, 100)[0] < 10
		&& SRC_PIXEL(200, MENTAT_FRAME_TOP)[0] > 80
		&& SRC_PIXEL(200, MENTAT_FRAME_BOTTOM)[0] > 80;

	ALLEGRO_BITMAP *overlay = NULL;

	if (valid)
		overlay = al_create_bitmap(MENTAT_FRAME_THICKNESS, rows);

	ALLEGRO_LOCKED_REGION *out = NULL;
	if (overlay != NULL)
		out = al_lock_bitmap(overlay, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

	if (out == NULL) {
		al_unlock_bitmap(src);
		al_destroy_bitmap(overlay);
		return NULL;
	}

	for (int oy = 0; oy < rows; oy++) {
		for (int ox = 0; ox < MENTAT_FRAME_THICKNESS; ox++) {
			const int x = x0 + ox;
			const int y = top + oy;

			/* How many layers out from the screen, on each side. */
			const int lr = x - MENTAT_FRAME_RIGHT;
			const int lt = (y < MENTAT_FRAME_TOP) ? MENTAT_FRAME_TOP - y : 0;
			const int lb = (y > MENTAT_FRAME_BOTTOM) ? y - MENTAT_FRAME_BOTTOM : 0;

			const unsigned char *s;

			if (lr >= lt && lr >= lb) {
				/* Right bar: a row of the top bar, turned into a column. */
				const int along = 150 + (((y - 150) % 100) + 100) % 100;
				s = SRC_PIXEL(along, MENTAT_FRAME_TOP - lr);
			} else if (lt >= lb) {
				const int along = 150 + (((x - 150) % 100) + 100) % 100;
				s = SRC_PIXEL(along, MENTAT_FRAME_TOP - lt);
			} else {
				/* The bottom bar, from the part that the mentat does not cover. */
				const int along = 170 + (((x - 170) % 100) + 100) % 100;
				s = SRC_PIXEL(along, MENTAT_FRAME_BOTTOM + lb);
			}

			unsigned char *d = &((unsigned char *)out->data)[out->pitch * oy + out->pixel_size * ox];

			d[0] = s[0];
			d[1] = s[1];
			d[2] = s[2];
			d[3] = 0xFF;
		}
	}

#undef SRC_PIXEL

	al_unlock_bitmap(overlay);
	al_unlock_bitmap(src);
	return overlay;
}

static ALLEGRO_BITMAP *
VideoA5_GetMentatFrame(ALLEGRO_BITMAP *src)
{
	int free_slot = -1;

	for (int i = 0; i < (int)lengthof(s_mentatFrame); i++) {
		if (s_mentatFrame[i].src == src)
			return s_mentatFrame[i].overlay;

		if (s_mentatFrame[i].src == NULL && free_slot < 0)
			free_slot = i;
	}

	/* Not made yet (or no room, in which case the oldest is replaced). */
	if (free_slot < 0) {
		free_slot = 0;
		al_destroy_bitmap(s_mentatFrame[0].overlay);
	}

	s_mentatFrame[free_slot].src = src;
	s_mentatFrame[free_slot].overlay = VideoA5_MakeMentatFrame(src);

	return s_mentatFrame[free_slot].overlay;
}

/* For pictures that are not laid out like the standard mentat screens (the
 * Bene Gesserit, Fremen, Sardaukar and Mercenary ones, and those of custom
 * campaigns), the bar on the right is made by stretching the last column of
 * the picture outwards and fading it to black, as there is no wall to continue.
 */
static void
VideoA5_DrawEdgeFade(ALLEGRO_BITMAP *bmp, float x, float h, float right)
{
	const int slices = 24;
	const float w = al_get_bitmap_width(bmp);
	const float length = min(right, 320.0f);

	if (length < 0.5f)
		return;

	const float sw = length / slices;

	for (int i = 0; i < slices; i++) {
		const float t = (i + 0.5f) / slices;
		const float c = 0.75f * (1.0f - t) * (1.0f - t);
		const ALLEGRO_COLOR tint = al_map_rgba_f(c, c, c, 1.0f);

		/* The last column of the picture, stretched out. */
		al_draw_tinted_scaled_bitmap(bmp, tint, w - 1, 0, 1, h, x + i * sw, 0, sw, h, 0);
	}
}

/* A picture can be carried on to the right by gfx/widescreen/<name>.png, of the
 * same height (e.g. gfx/widescreen/MENTATA.png for MENTATA.CPS), which is drawn
 * straight after it.  Only Dune II's own pictures have one, as a campaign's
 * picture of the same name may be different.
 */
static ALLEGRO_BITMAP *
VideoA5_GetWidescreenPicture(CPSStore *cps)
{
	if (cps->wide_loaded)
		return cps->wide;

	cps->wide_loaded = true;

	if (strchr(cps->filename, '/') != NULL)
		return NULL;

	char name[128];
	snprintf(name, sizeof(name), "%s", cps->filename);

	char *ext = strrchr(name, '.');
	if (ext != NULL)
		*ext = '\0';

	char path[PATH_MAX];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(path, sizeof(path), "%s/gfx/widescreen/%s.png", g_dune_data_dir, name);
#pragma GCC diagnostic pop

	if (!al_filename_exists(path))
		return NULL;

	cps->wide = al_load_bitmap(path);

	if (cps->wide != NULL && al_get_bitmap_height(cps->wide) != al_get_bitmap_height(cps->bmp)) {
		fprintf(stderr, "%s: not %d pixels high, ignored\n", path, al_get_bitmap_height(cps->bmp));
		al_destroy_bitmap(cps->wide);
		cps->wide = NULL;
	}

	return cps->wide;
}

/* How much wider than the original the screen in the last drawn mentat picture is. */
static int s_mentatExtraWidth = 0;

int
VideoA5_GetMentatExtraWidth(void)
{
	return s_mentatExtraWidth;
}

/* The rows of that screen: 48 to 159 in the original, more if there is a picture for it. */
static bool s_mentatScreenTall = false;

int
VideoA5_GetMentatScreenTop(void)
{
	return s_mentatScreenTall ? 34 : 48;
}

int
VideoA5_GetMentatScreenHeight(void)
{
	return s_mentatScreenTall ? 132 : 112;
}

/* Fill the area around a more detailed mentat picture with the planks from its top.
 * The picture itself is drawn extra wider than w.
 */
static void
VideoA5_DrawHiresWall(ALLEGRO_BITMAP *hires, ALLEGRO_COLOR tint, float w, float h, float extra,
		float x1, float y1, float x2, float y2)
{
	const float bandTop = 3.0f, bandH = 19.0f;
	const float hiresW = al_get_bitmap_width(hires);
	const float zoomY = al_get_bitmap_height(hires) / h;

	if (x1 > -0.5f && y1 > -0.5f && x2 < w + extra + 0.5f && y2 < h + 0.5f)
		return;

	/* Every other one is mirrored, so the joins do not show. */
	for (int j = (int)floorf(y1 / bandH); j * bandH < y2; j++) {
		for (int i = (int)floorf(x1 / w); i * w < x2; i++) {
			const int flags = ((i & 1) ? ALLEGRO_FLIP_HORIZONTAL : 0) | ((j & 1) ? ALLEGRO_FLIP_VERTICAL : 0);

			al_draw_tinted_scaled_bitmap(hires, tint, 0, bandTop * zoomY, hiresW, bandH * zoomY,
					i * w + ((i > 0) ? extra : 0.0f), j * bandH, w, bandH, flags);
		}
	}
}

/* Draw a full-screen CPS picture, and fill the empty bars that a window of
 * another shape than 4:3 leaves around it.  Where the picture is a mentat
 * screen, the TV frame is first completed on the right, and then a wall is
 * built to fill the rest, from a band of the picture's own wall that is
 * repeated at its true size (its seams run the whole height of the band, so
 * they carry on from one repeat to the next).  All of it is made at load
 * time from the picture itself, so nothing is stored or changed on disk.
 * Where the picture has a gfx/widescreen/<name>.png, that is drawn to its
 * right instead of the made frame, and the made wall only shows beyond it.
 */
void
VideoA5_DrawCPSFill(enum SearchDirectory dir, const char *filename)
{
	const float band = 20.0f;      /* Rows of the picture that are just wall (an even number). */
	const float bandTop = 3.0f;    /* ... starting a little below the very top edge. */

	CPSStore *cps = VideoA5_LoadCPS(dir, filename);

	s_mentatExtraWidth = 0;
	s_mentatScreenTall = false;

	if (cps == NULL)
		return;

	const ScreenDiv *div = &g_screenDiv[SCREENDIV_MENU];
	ALLEGRO_BITMAP *target = al_get_target_bitmap();
	const float w = al_get_bitmap_width(cps->bmp);
	const float h = al_get_bitmap_height(cps->bmp);

	if (getenv("DD_DUMP_CPS") != NULL) {
		char name[128];

		snprintf(name, sizeof(name), "cps_dump_%s.png", filename);
		al_save_bitmap(name, cps->bmp);
	}

	/* The bars, in the units of the picture. */
	const float left = div->x / div->scalex;
	const float top = div->y / div->scaley;
	const float right = al_get_bitmap_width(target) / div->scalex - w - left;
	const float bottom = al_get_bitmap_height(target) / div->scaley - h - top;

	/* A little darker than the picture, as it is further from the light. */
	const ALLEGRO_COLOR tint = al_map_rgba_f(0.85f, 0.85f, 0.85f, 1.0f);

	/* A more detailed picture is wide already.  Beyond it, its edges carry on in the shade. */
	ALLEGRO_BITMAP *hires = VideoA5_GetHiresPicture(cps);

	if (hires != NULL) {
		const ALLEGRO_BITMAP *normal = hires;
		const float hiresH = al_get_bitmap_height(hires);
		const float hiresW = al_get_bitmap_width(hires);
		const float fullW = 1.2f * hiresW * h / hiresH;    /* The original's pixels are higher than wide. */

		/* As far as there is room, the screen in the wall is made wider, up to 16:9: the
		 * part of the picture left of the cut is drawn as it is, and the part right of it
		 * further to the right, starting earlier, so the frame and the wall carry on.
		 */
		if (strncmp(filename, "MENTAT", 6) == 0)
			s_mentatExtraWidth = clamp(0, (int)(w + right) - (MENTAT_FRAME_RIGHT + 18), MENTAT_EXTRA_WIDTH_MAX);

		/* A wide screen is also made higher, so that the pictures fit in. */
		if (s_mentatExtraWidth >= MENTAT_TALL_EXTRA_WIDTH) {
			if (!cps->tall_loaded) {
				cps->tall_loaded = true;
				cps->tall = VideoA5_LoadHires(cps, ".tall.png");
			}

			if (cps->tall != NULL)
				hires = cps->tall;
		}

		s_mentatScreenTall = (hires != normal);

		const float extra = s_mentatExtraWidth;
		const float cut = MENTAT_FRAME_CUT;
		const float zoomX = hiresW / fullW;

		VideoA5_DrawHiresWall(hires, tint, fullW, h, extra, -left, -top, w + right, h + bottom);

		if (s_mentatExtraWidth <= 0) {
			al_draw_scaled_bitmap(hires, 0, 0, hiresW, hiresH, 0, 0, fullW, h, 0);
		} else {
			const float from = cut - extra;

			al_draw_scaled_bitmap(hires, 0, 0, cut * zoomX, hiresH, 0, 0, cut, h, 0);
			al_draw_scaled_bitmap(hires, from * zoomX, 0, hiresW - from * zoomX, hiresH, cut, 0, fullW - from, h, 0);
		}
		return;
	}

	ALLEGRO_BITMAP *frame = VideoA5_GetMentatFrame(cps->bmp);
	ALLEGRO_BITMAP *wide = VideoA5_GetWidescreenPicture(cps);
	const float wideW = (wide != NULL) ? al_get_bitmap_width(wide) : 0.0f;

	/* Pictures that are not laid out like the standard mentat screens just fade out. */
	if (frame == NULL) {
		al_draw_bitmap(cps->bmp, 0, 0, 0);

		if (wide != NULL && right > 0.5f) {
			al_draw_bitmap(wide, w, 0, 0);
			VideoA5_DrawEdgeFade(wide, w + wideW, h, right - wideW);
		} else {
			VideoA5_DrawEdgeFade(cps->bmp, w, h, right);
		}
		return;
	}

	/* The Bene Gesserit picture has hair in the top band at its left, so only the clean
	 * part of the band is used (a whole number of the 20 pixel repeats of its pattern).
	 */
	float srcX = 0.0f;
	float srcW = w;

	const bool bricks = (strstr(filename, "MENTATM") != NULL);

	if (bricks) {
		srcX = 140.0f;
		srcW = 160.0f;
	}

	/* Side bars: the band repeated down the bar at its true size. */
	for (int side = 0; side < 2; side++) {
		const float bar = (side == 0) ? left : right;
		const float x0 = (side == 0) ? -left : w;

		/* The Bene Gesserit picture's right bar: the top strip and the bottom strip carried on
		 * across, and the bricks from the far left of the picture in between.
		 */
		if (bricks && side == 1) {
			const float stripTop = 24.0f;      /* The top strip is rows 0..23, ... */
			const float stripBottom = 175.0f;  /* ... the bottom one 175.. */
			const float brickW = 22.0f;        /* A brick tile: x 0..21, y 24..63. */
			const float brickH = 40.0f;

			for (float x = 0.0f; x < bar - 0.01f; x += srcW) {
				const float tw = min(srcW, bar - x);

				al_draw_tinted_bitmap_region(cps->bmp, tint, srcX, 0, tw, stripTop, x0 + x, 0, 0);
				al_draw_tinted_bitmap_region(cps->bmp, tint, srcX, stripBottom, tw, h - stripBottom, x0 + x, stripBottom, 0);
			}

			for (float x = 0.0f; x < bar - 0.01f; x += brickW) {
				for (float y = stripTop; y < stripBottom - 0.01f; y += brickH)
					al_draw_tinted_bitmap_region(cps->bmp, tint, 0, stripTop,
						min(brickW, bar - x), min(brickH, stripBottom - y), x0 + x, y, 0);
			}

			continue;
		}

		for (float x = 0.0f; x < bar - 0.01f; x += srcW) {
			const float tw = min(srcW, bar - x);

			/* The left bar is tiled from the picture outwards. */
			const float dx = (side == 0) ? x0 + bar - x - tw : x0 + x;
			const float sx = (side == 0) ? srcX + srcW - tw : srcX;

			for (float y = 0.0f; y < h; y += band)
				al_draw_tinted_bitmap_region(cps->bmp, tint, sx, bandTop, tw, min(band, h - y), dx, y, 0);
		}
	}

	/* Tall windows: bars above and below, with the band as it is. */
	for (int side = 0; side < 2; side++) {
		const float bar = (side == 0) ? top : bottom;

		for (float y = 0.0f; y < bar - 0.01f; y += band) {
			const float th = min(band, bar - y);
			const float dy = (side == 0) ? -(y + th) : h + y;

			for (float x = -left; x < w + right; x += w)
				al_draw_tinted_bitmap_region(cps->bmp, tint, 0, bandTop, min(w, w + right - x), th, x, dy, 0);
		}
	}

	al_draw_bitmap(cps->bmp, 0, 0, 0);

	/* The right side of the TV frame, if there is a bar to the right of it. */
	float edge = w;

	if (right > 0.5f) {
		if (wide != NULL) {
			al_draw_bitmap(wide, w, 0, 0);
			edge = w + wideW;
		} else {
			al_draw_bitmap(frame, MENTAT_FRAME_RIGHT + 1, MENTAT_FRAME_TOP - MENTAT_FRAME_THICKNESS, 0);
			edge = MENTAT_FRAME_RIGHT + 1 + MENTAT_FRAME_THICKNESS;
		}

		/* A soft shadow along the edge of the frame (or the picture), so the join is not hard. */
		for (int i = 0; (edge < w + right) && (i < 8); i++) {
			const float alpha = 0.5f * (1.0f - i / 8.0f);

			al_draw_filled_rectangle(edge + i, 0, edge + i + 1.0f, h, al_map_rgba_f(0.0f, 0.0f, 0.0f, alpha));
		}
	}

	if (left > 0.5f) {
		for (int i = 0; i < 8; i++) {
			const float alpha = 0.5f * (1.0f - i / 8.0f);

			al_draw_filled_rectangle(-(i + 1.0f), 0, -(float)i, h, al_map_rgba_f(0.0f, 0.0f, 0.0f, alpha));
		}
	}
}

void
VideoA5_DrawCPSCoordinates(enum SearchDirectory dir, const char *filename, int dx, int dy)
{
	CPSStore *cps = VideoA5_LoadCPS(dir, filename);

	if (cps != NULL)
		al_draw_bitmap(cps->bmp, dx, dy, 0);
}

void
VideoA5_DrawCPSRegion(enum SearchDirectory dir, const char *filename, int sx, int sy, int dx, int dy, int w, int h)
{
	CPSStore *cps = VideoA5_LoadCPS(dir, filename);

	if (cps != NULL)
		al_draw_bitmap_region(cps->bmp, sx, sy, w, h, dx, dy, 0);
}

/* The top or bottom of the side bar, made as wide as the side bar is now by
 * drawing a piece from its middle twice.  That piece is a whole number of twists
 * of the rope, so it does not show.  The bottom is made higher in the same way.
 */
static void
VideoA5_DrawSidebarPiece(const struct CPSSpecialCoord *coord, int sx, int sy, float x, float y, float scale)
{
	const int extra_w = SIDEBAR_WIDTH - SIDEBAR_WIDTH_ORIGINAL;
	const int extra_h = (coord == &cps_special_coord[CPS_SIDEBAR_BOTTOM]) ? GFX_RadarHeaderHeight() : 0;
	const int split_x = 56;
	const int split_y = (extra_h > 0) ? 53 : coord->h;

	/* From, size and to. */
	const int col[3][3] = {
		{ 0, split_x, 0 }, { split_x - extra_w, extra_w, split_x }, { split_x, coord->w - split_x, split_x + extra_w }
	};
	const int row[3][3] = {
		{ 0, split_y, 0 }, { split_y - extra_h, extra_h, split_y }, { split_y, coord->h - split_y, split_y + extra_h }
	};

	for (int j = 0; j < 3; j++) {
		for (int i = 0; row[j][1] > 0 && i < 3; i++) {
			al_draw_scaled_bitmap(interface_texture, sx + col[i][0], sy + row[j][0], col[i][1], row[j][1],
					x + scale * col[i][2], y + scale * row[j][2], scale * col[i][1], scale * row[j][1], 0);
		}
	}
}

void
VideoA5_DrawCPSSpecial(enum CPSID cpsID, enum HouseType houseID, int x, int y)
{
	const unsigned char tint[HOUSE_NEUTRAL][3] = {
		{ 0x98, 0x00, 0x00 }, { 0x28, 0x3C, 0x98 }, { 0x24, 0x98, 0x24 }, { 0x98, 0x4C, 0x04 }, { 0xA8, 0x30, 0xA8 }, { 0x98, 0x68, 0x00 }
	};
	assert(cpsID < CPS_SPECIAL_MAX);
	assert(houseID < HOUSE_NEUTRAL);

	const struct CPSSpecialCoord *coord = &cps_special_coord[cpsID];

	int sx = coord->tx;
	int sy = coord->ty;

	if (CPS_CONQUEST_EN <= cpsID && cpsID <= CPS_CONQUEST_DE) {
		const ALLEGRO_COLOR col = al_map_rgb(tint[houseID][0], tint[houseID][1], tint[houseID][2]);

		al_draw_bitmap_region(interface_texture, sx, sy, coord->w, coord->h, x, y, 0);
		al_draw_tinted_bitmap_region(interface_texture, col, sx, sy + 30, coord->w, 20, x, y, 0);
		return;
	}

	if (cpsID == CPS_MENUBAR_MIDDLE && PillarA5_DrawMarble(x, y))
		return;

	if (CPS_SIDEBAR_TOP <= cpsID && cpsID <= CPS_SIDEBAR_BOTTOM) {
		sx += 17 * houseID;

		if (cpsID == CPS_SIDEBAR_BOTTOM) {
			sy += 23 * houseID;
		} else {
			sy += 4 * houseID;
		}
	}

	if (coord->w == SIDEBAR_WIDTH_ORIGINAL) {
		VideoA5_DrawSidebarPiece(coord, sx, sy, x, y, 1.0f);
		return;
	}

	al_draw_bitmap_region(interface_texture, sx, sy, coord->w, coord->h, x, y, 0);
}

void
VideoA5_DrawCPSSpecialScale(enum CPSID cpsID, enum HouseType houseID, int x, int y, float scale)
{
	/* This is only used to draw interface when rendering the blur brush. */
	assert(CPS_SIDEBAR_TOP <= cpsID && cpsID <= CPS_SIDEBAR_BOTTOM);
	assert(houseID < HOUSE_NEUTRAL);

	const struct CPSSpecialCoord *coord = &cps_special_coord[cpsID];
	int sx = coord->tx + 17 * houseID;
	int sy = coord->ty;

	if (cpsID == CPS_SIDEBAR_BOTTOM) {
		sy += 23 * houseID;
	} else {
		sy += 4 * houseID;
	}

	if (coord->w == SIDEBAR_WIDTH_ORIGINAL) {
		VideoA5_DrawSidebarPiece(coord, sx, sy, x, y, scale);
		return;
	}

	al_draw_scaled_bitmap(interface_texture, sx, sy, coord->w, coord->h,
			x, y, scale * coord->w, scale * coord->h, 0);
}

FadeInAux *
Video_InitFadeInCPS(const char *filename, int x, int y, int w, int h, bool fade_in)
{
	CPSStore *cps = VideoA5_LoadCPS(SEARCHDIR_GLOBAL_DATA_DIR, filename);
	if (cps == NULL)
		return NULL;

	FadeInAux *aux = VideoA5_InitFadeInSprite(cps->bmp, x, y, w, h, fade_in);

	aux->surface = (strcmp(filename, "DUNEMAP.CPS") == 0);
	return aux;
}

/*--------------------------------------------------------------*/

static int
VideoA5_NumIconsInGroup(enum IconMapEntries group)
{
	if (!(0 < group && group < ICM_ICONGROUP_EOF))
		return 0;

	/* group == ICM_ICONGROUP_RADAR_OUTPOST. */
	if (group + 1 == ICM_ICONGROUP_EOF) {
		return 24;
	} else {
		return g_iconMap[group + 1] - g_iconMap[group];
	}
}

static IconConnectivity *
VideoA5_CreateIconConnectivities(void)
{
	IconConnectivity *connect = calloc(ICONID_MAX, sizeof(connect[0]));
	assert(connect != NULL);

	for (enum StructureType s = STRUCTURE_PALACE; s < STRUCTURE_MAX; s++) {
		if (Structure_IsSlab(s))
			continue;

		const enum StructureLayout layout = g_table_structureInfo[s].layout;
		const enum IconMapEntries group = g_table_structureInfo[s].iconGroup;
		const int w = g_table_structure_layoutSize[layout].width;
		const int h = g_table_structure_layoutSize[layout].height;
		const int count = VideoA5_NumIconsInGroup(group);

		for (int idx0 = 0; idx0 < count; idx0 += w * h) {
			for (int i = 0; i < h; i++) {
				for (int j = 0; j < w; j++) {
					const uint16 iconID = g_iconMap[g_iconMap[group] + idx0 + (w * i + j)];

					/* Find icon to pad this icon with. */
					if (i > 0)   connect[iconID].iconU = g_iconMap[g_iconMap[group] + idx0 + (w * (i-1) + j)];
					if (i+1 < h) connect[iconID].iconD = g_iconMap[g_iconMap[group] + idx0 + (w * (i+1) + j)];
					if (j > 0)   connect[iconID].iconL = g_iconMap[g_iconMap[group] + idx0 + (w * i + (j-1))];
					if (j+1 < w) connect[iconID].iconR = g_iconMap[g_iconMap[group] + idx0 + (w * i + (j+1))];
				}
			}
		}
	}

	return connect;
}

static void
VideoA5_ExportIconGroup(enum IconMapEntries group, int num_common,
		int x, int y, int *retx, int *rety)
{
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int WINDOW_H = g_widgetProperties[WINDOWID_RENDER_TEXTURE].height;
	const int num = VideoA5_NumIconsInGroup(group);

	if (num_common < 0)
		num_common = num;

	for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
		GUI_Palette_CreateRemap(houseID);

		for (int idx = 0; idx < num; idx++) {
			const uint16 iconID = g_iconMap[g_iconMap[group] + idx];
			assert(iconID < ICONID_MAX);

			if (s_icon[iconID][houseID].sx != 0 || s_icon[iconID][houseID].sy != 0)
				continue;

			if ((idx >= num_common) || (houseID == HOUSE_HARKONNEN)) {
				VideoA5_GetNextXY(WINDOW_W, WINDOW_H, x, y, TILE_SIZE + 1, TILE_SIZE + 1, TILE_SIZE + 1, &x, &y);

				GFX_DrawSprite_(iconID, x, y, houseID);

				s_icon[iconID][houseID].sx = x;
				s_icon[iconID][houseID].sy = y;
				x += TILE_SIZE + 2;
			} else {
				s_icon[iconID][houseID] = s_icon[iconID][HOUSE_HARKONNEN];
			}
		}
	}

	*retx = 1;
	*rety = y + TILE_SIZE + 2;
}

static void
VideoA5_DrawIconPadding(ALLEGRO_BITMAP *membmp, IconConnectivity *connect)
{
	ALLEGRO_BITMAP *dup = al_clone_bitmap(membmp);

	if (dup == NULL)
		return;

	al_set_target_bitmap(membmp);

	for (uint16 iconID = 0; iconID < ICONID_MAX; iconID++) {
		const IconCoord *targ = &s_icon[iconID][HOUSE_HARKONNEN];

		if (targ->sx == 0 && targ->sy == 0)
			continue;

		for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
			const IconCoord *src;
			targ = &s_icon[iconID][houseID];

			if ((houseID != HOUSE_HARKONNEN) &&
					(targ->sx == s_icon[iconID][HOUSE_HARKONNEN].sx) &&
					(targ->sy == s_icon[iconID][HOUSE_HARKONNEN].sy))
				break;

			/* Pad the top of the icon with the top row of itself or the bottom row of the connected icon. */
			src = &s_icon[connect[iconID].iconU][houseID];
			if (connect[iconID].iconU == 0) {
				al_draw_bitmap_region(dup, targ->sx, targ->sy, TILE_SIZE, 1.0f,
						targ->sx, targ->sy - 1.0f, 0);
			} else if (src->sx != 0 && src->sy != 0) {
				al_draw_bitmap_region(dup, src->sx, src->sy + TILE_SIZE - 1.0f, TILE_SIZE, 1.0f,
						targ->sx, targ->sy - 1.0f, 0);
			}

			/* Pad the bottom. */
			src = &s_icon[connect[iconID].iconD][houseID];
			if (connect[iconID].iconD == 0) {
				al_draw_bitmap_region(dup, targ->sx, targ->sy + TILE_SIZE - 1.0f, TILE_SIZE, 1.0f,
						targ->sx, targ->sy + TILE_SIZE, 0);
			} else if (src->sx != 0 && src->sy != 0) {
				al_draw_bitmap_region(dup, src->sx, src->sy, TILE_SIZE, 1.0f,
						targ->sx, targ->sy + TILE_SIZE, 0);
			}

			/* Pad the left. */
			src = &s_icon[connect[iconID].iconL][houseID];
			if (connect[iconID].iconL == 0) {
				al_draw_bitmap_region(dup, targ->sx, targ->sy, 1.0f, TILE_SIZE,
						targ->sx - 1.0f, targ->sy, 0);
			} else if (src->sx != 0 && src->sy != 0) {
				al_draw_bitmap_region(dup, src->sx + TILE_SIZE - 1.0f, src->sy, 1.0f, TILE_SIZE,
						targ->sx - 1.0f, targ->sy, 0);
			}

			/* Pad the right. */
			src = &s_icon[connect[iconID].iconR][houseID];
			if (connect[iconID].iconR == 0) {
				al_draw_bitmap_region(dup, targ->sx + TILE_SIZE - 1.0f, targ->sy, 1.0f, TILE_SIZE,
						targ->sx + TILE_SIZE, targ->sy, 0);
			} else if (src->sx != 0 && src->sy != 0) {
				al_draw_bitmap_region(dup, src->sx, src->sy, 1.0f, TILE_SIZE,
						targ->sx + TILE_SIZE, targ->sy, 0);
			}
		}
	}

	al_destroy_bitmap(dup);
}

static void
VideoA5_ExportWindtrapOverlay(unsigned char *buf, uint16 iconID,
		int x, int y, int *retx, int *rety)
{
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int WINDOW_H = g_widgetProperties[WINDOWID_RENDER_TEXTURE].height;
	const int idx = ICONID_MAX - (iconID - g_iconMap[g_iconMap[ICM_ICONGROUP_WINDTRAP_POWER] + 8]) - 1;

	if (s_icon[idx][HOUSE_HARKONNEN].sx != 0 || s_icon[idx][HOUSE_HARKONNEN].sy != 0)
		return;

	VideoA5_GetNextXY(WINDOW_W, WINDOW_H, x, y, TILE_SIZE, TILE_SIZE, TILE_SIZE, &x, &y);
	GFX_DrawSprite_(iconID, x, y, HOUSE_HARKONNEN);

	for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
		s_icon[idx][houseID].sx = x;
		s_icon[idx][houseID].sy = y;
	}

	VideoA5_CreateWhiteMaskIndexed(buf, WINDOW_W, x, y, x, y, TILE_SIZE, TILE_SIZE, WINDTRAP_COLOUR);

	*retx = x + TILE_SIZE + 1;
	*rety = y;
}

#if 0
static ALLEGRO_BITMAP *
VideoA5_InitExternalTiles(const char *mapfile, const char *bmpfile, int size)
{
	ALLEGRO_BITMAP *dst = NULL;
	char filename[1024];
	assert(size == 16 || size == 32 || size == 48);

	snprintf(filename, sizeof(filename), "%s/gfx/%s", g_dune_data_dir, mapfile);
	FILE *fp = fopen(filename, "r");
	if (fp == NULL)
		return NULL;

	snprintf(filename, sizeof(filename), "%s/gfx/%s", g_dune_data_dir, bmpfile);
	ALLEGRO_BITMAP *src = al_load_bitmap(filename);
	if (src == NULL)
		goto end;

	int w, h, c;
	if (fscanf(fp, "%d %d\n", &w, &h) != 2)
		goto end;

	do {
		c = fgetc(fp);
	} while (c != EOF && c != '\n');

	if (size != 16) {
		dst = al_create_bitmap(w, h);
		if (dst == NULL)
			goto end;
	} else {
		dst = icon_texture;
	}

	al_set_target_bitmap(dst);

	int sx = 0, sy = 0;
	int dx = 1, dy = 1;
	while (!feof(fp)) {
		int iconID;

		if (fscanf(fp, "%d", &iconID) != 1) {
			/* Skip until next line. */
			do {
				c = fgetc(fp);
			} while (c != EOF && c != '\n');

			sx = 0;
			sy += size;
			continue;
		}

		if (iconID <= 0 || iconID >= ICONID_MAX) {
			sx += size;
			continue;
		}

		for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
			IconCoord *coord = &s_icon[iconID][houseID];

			if (houseID != HOUSE_HARKONNEN &&
					coord->sx == s_icon[iconID][HOUSE_HARKONNEN].sx &&
					coord->sy == s_icon[iconID][HOUSE_HARKONNEN].sy) {
				if (size == 32) {
					coord->sx32 = s_icon[iconID][HOUSE_HARKONNEN].sx32;
					coord->sy32 = s_icon[iconID][HOUSE_HARKONNEN].sy32;
				} else if (size == 48) {
					coord->sx48 = s_icon[iconID][HOUSE_HARKONNEN].sx48;
					coord->sy48 = s_icon[iconID][HOUSE_HARKONNEN].sy48;
				}
			} else {
				if (size == 16) {
					dx = coord->sx;
					dy = coord->sy;
				} else {
					VideoA5_GetNextXY(w, h, dx, dy, size + 1, size + 1, size + 1, &dx, &dy);
				}

				al_draw_bitmap_region(src, sx, sy, size, size, dx, dy, 0);

				/* Remap. */
				if (houseID != HOUSE_HARKONNEN) {
					ALLEGRO_LOCKED_REGION *reg;

					reg = al_lock_bitmap_region(dst, dx, dy, size, size, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READWRITE);
					assert(reg != NULL);

					for (int y = 0; y < size; y++) {
						unsigned char *row = &((unsigned char *)reg->data)[reg->pitch*y];

						for (int x = 0; x < size; x++) {
							for (int c = 144; c <= 150; c++) {
								if (memcmp(&row[reg->pixel_size * x], &paletteRGB[3*c], 3) == 0) {
									row[reg->pixel_size * x + 0] = paletteRGB[3 * (c + 16 * houseID) + 0];
									row[reg->pixel_size * x + 1] = paletteRGB[3 * (c + 16 * houseID) + 1];
									row[reg->pixel_size * x + 2] = paletteRGB[3 * (c + 16 * houseID) + 2];
									break;
								}
							}
						}
					}

					al_unlock_bitmap(dst);
				}

				if (size == 32) {
					coord->sx32 = dx;
					coord->sy32 = dy;
				} else if (size == 48) {
					coord->sx48 = dx;
					coord->sy48 = dy;
				}

				dx += size + 2;
			}
		}

		sx += size;
	}

end:

	fclose(fp);
	al_destroy_bitmap(src);

	return dst;
}
#endif

static void
VideoA5_CreateInvalidPlacementMask(int x1, int y1)
{
	for (enum StructureLayout layout = STRUCTURE_LAYOUT_1x1; layout <= STRUCTURE_LAYOUT_3x3; layout++) {
		const int w = g_table_structure_layoutSize[layout].width;
		const int h = g_table_structure_layoutSize[layout].height;
		const int x2 = x1 + w * TILE_SIZE - 1;
		const int y2 = y1 + h * TILE_SIZE - 1;

		Prim_Rect_i(x1, y1, x2, y2, 0xFF);
		Prim_Line(x1 + 0.5f, y1 + 0.5f, x2 + 0.5f, y2 + 0.5f, 0xFF, 0.0f);
		Prim_Line(x2 + 0.5f, y1 + 0.5f, x1 + 0.5f, y2 + 0.5f, 0xFF, 0.0f);

		x1 += w * TILE_SIZE + 1;
	}
}

static void
VideoA5_MaskDebrisTiles(ALLEGRO_BITMAP *membmp)
{
	const struct {
		int maskx, masky;
		enum IconMapEntries group;
		int idx;
	} rubble[1 + 4 + 4 + 9] = {
		{  0,  0, ICM_ICONGROUP_BASE_DEFENSE_TURRET, 1},
		{  0, 16, ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 4 },
		{ 16, 16, ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 5 },
		{  0, 32, ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 6 },
		{ 16, 32, ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 7 },
		{  0, 16, ICM_ICONGROUP_RADAR_OUTPOST, 4 },
		{ 16, 16, ICM_ICONGROUP_RADAR_OUTPOST, 5 },
		{  0, 32, ICM_ICONGROUP_RADAR_OUTPOST, 6 },
		{ 16, 32, ICM_ICONGROUP_RADAR_OUTPOST, 7 },
		{ 32,  0, ICM_ICONGROUP_HOUSE_PALACE,  9 },
		{ 48,  0, ICM_ICONGROUP_HOUSE_PALACE, 10 },
		{ 64,  0, ICM_ICONGROUP_HOUSE_PALACE, 11 },
		{ 32, 16, ICM_ICONGROUP_HOUSE_PALACE, 12 },
		{ 48, 16, ICM_ICONGROUP_HOUSE_PALACE, 13 },
		{ 64, 16, ICM_ICONGROUP_HOUSE_PALACE, 14 },
		{ 32, 32, ICM_ICONGROUP_HOUSE_PALACE, 15 },
		{ 48, 32, ICM_ICONGROUP_HOUSE_PALACE, 16 },
		{ 64, 32, ICM_ICONGROUP_HOUSE_PALACE, 17 },
	};

	char filename[PATH_MAX];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(filename, sizeof(filename), "%s/gfx/rubblemask.png", g_dune_data_dir);
#pragma GCC diagnostic pop

	ALLEGRO_BITMAP *mask = al_load_bitmap(filename);
	if (mask == NULL)
		return;

	for (int i = 0; i < 1 + 4 + 4 + 9; i++) {
		const uint16 iconID = g_iconMap[g_iconMap[rubble[i].group] + rubble[i].idx];
		const IconCoord *coord = &s_icon[iconID][HOUSE_HARKONNEN];

		ALLEGRO_LOCKED_REGION *read = al_lock_bitmap_region(mask, rubble[i].maskx, rubble[i].masky, TILE_SIZE, TILE_SIZE, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READONLY);
		ALLEGRO_LOCKED_REGION *write = al_lock_bitmap_region(membmp, coord->sx, coord->sy, TILE_SIZE, TILE_SIZE, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READWRITE);

		for (int y = 0; y < TILE_SIZE; y++) {
			unsigned char *read_row = &((unsigned char *)read->data)[read->pitch*y];
			unsigned char *write_row = &((unsigned char *)write->data)[write->pitch*y];

			for (int x = 0; x < TILE_SIZE; x++) {
				/* Use read's red channel as the write's alpha. */
				write_row[write->pixel_size*x + 3] = read_row[read->pixel_size*x];
			}
		}

		al_unlock_bitmap(membmp);
		al_unlock_bitmap(mask);
	}

	al_destroy_bitmap(mask);
}

static const struct {
	int num_common;
	enum IconMapEntries group;
} icon_data[] = {
	{ -1, ICM_ICONGROUP_ROCK_CRATERS },
	{ -1, ICM_ICONGROUP_SAND_CRATERS },
	{ -1, ICM_ICONGROUP_FLY_MACHINES_CRASH },
	{ -1, ICM_ICONGROUP_SAND_TRACKS },
	{ -1, ICM_ICONGROUP_WALLS },
	{ -1, ICM_ICONGROUP_FOG_OF_WAR },
	{ -1, ICM_ICONGROUP_CONCRETE_SLAB },
	{ -1, ICM_ICONGROUP_LANDSCAPE },
	{ -1, ICM_ICONGROUP_SPICE_BLOOM },
	{ -1, ICM_ICONGROUP_BASE_DEFENSE_TURRET },
	{ -1, ICM_ICONGROUP_BASE_ROCKET_TURRET },

	{  0, ICM_ICONGROUP_SAND_DEAD_BODIES },
	{ 18, ICM_ICONGROUP_HOUSE_PALACE },
	{  8, ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY },
	{ 12, ICM_ICONGROUP_HEAVY_VEHICLE_FACTORY },
	{ 12, ICM_ICONGROUP_HI_TECH_FACTORY },
	{  8, ICM_ICONGROUP_IX_RESEARCH },
	{  8, ICM_ICONGROUP_WOR_TROOPER_FACILITY },
	{  8, ICM_ICONGROUP_CONSTRUCTION_YARD },
	{  8, ICM_ICONGROUP_INFANTRY_BARRACKS },
	{  8, ICM_ICONGROUP_WINDTRAP_POWER },
	{ 18, ICM_ICONGROUP_STARPORT_FACILITY },
	{ 12, ICM_ICONGROUP_SPICE_REFINERY },
	{ 12, ICM_ICONGROUP_VEHICLE_REPAIR_CENTRE },
	{  8, ICM_ICONGROUP_SPICE_STORAGE_SILO },
	{  8, ICM_ICONGROUP_RADAR_OUTPOST },

	{  0, ICM_ICONGROUP_EOF }
};

/* The ground of the detailed terrain is painted after these. */
static void
VideoA5_ReadGroundIcons(ALLEGRO_BITMAP *membmp)
{
	al_lock_bitmap(membmp, ALLEGRO_PIXEL_FORMAT_ANY, ALLEGRO_LOCK_READONLY);

	for (uint16 iconID = 0; iconID < ICONID_MAX; iconID++) {
		const IconCoord *coord = &s_icon[iconID][HOUSE_HARKONNEN];
		unsigned char rgb[TILE_SIZE * TILE_SIZE][3];

		if (coord->sx == 0 || coord->sy == 0
				|| !(iconID == g_builtSlabSpriteID || (g_landscapeSpriteID <= iconID && iconID <= g_bloomSpriteID + 1)))
			continue;

		for (int i = 0; i < TILE_SIZE * TILE_SIZE; i++) {
			al_unmap_rgb(al_get_pixel(membmp, coord->sx + i % TILE_SIZE, coord->sy + i / TILE_SIZE),
					&rgb[i][0], &rgb[i][1], &rgb[i][2]);
		}

		Terrain_SetIcon(iconID, rgb[0]);
	}

	al_unlock_bitmap(membmp);
	Terrain_ReadIcons();
}

/* Landing pads, in pixels within the building: they are flat, throw no shadow, and are solid. */
static const struct { enum IconMapEntries group; int x, y, w, h; } s_pads[] = {
	{ ICM_ICONGROUP_SPICE_REFINERY, 32, 0, 16, 32 },
	{ ICM_ICONGROUP_STARPORT_FACILITY, 0, 16, 32, 32 },
	{ ICM_ICONGROUP_HI_TECH_FACTORY, 25, 0, 23, 11 },
	{ ICM_ICONGROUP_HI_TECH_FACTORY, 35, 11, 13, 10 },
};

static bool
VideoA5_IsPad(enum IconMapEntries group, int x, int y)
{
	for (unsigned int i = 0; i < lengthof(s_pads); i++) {
		if (s_pads[i].group == group
				&& s_pads[i].x <= x && x < s_pads[i].x + s_pads[i].w
				&& s_pads[i].y <= y && y < s_pads[i].y + s_pads[i].h)
			return true;
	}

	return false;
}

/* Parts of buildings, in pixels, that have the colours of the floor but are not floor. */
static const struct { enum IconMapEntries group; int x, y, w, h; } s_solid[] = {
	{ ICM_ICONGROUP_WOR_TROOPER_FACILITY, 11, 16, 1, 4 },       /* The flagpole. */
	{ ICM_ICONGROUP_WOR_TROOPER_FACILITY, 19, 17, 13, 12 },     /* The dome. */
	{ ICM_ICONGROUP_RADAR_OUTPOST, 3, 3, 27, 18 },              /* The roof and the sides. */
	{ ICM_ICONGROUP_RADAR_OUTPOST, 6, 21, 21, 10 },             /* The front. */
	{ ICM_ICONGROUP_INFANTRY_BARRACKS, 1, 0, 12, 14 },          /* Three houses, with their fronts. */
	{ ICM_ICONGROUP_INFANTRY_BARRACKS, 6, 14, 7, 1 },
	{ ICM_ICONGROUP_INFANTRY_BARRACKS, 1, 15, 12, 14 },
	{ ICM_ICONGROUP_INFANTRY_BARRACKS, 6, 29, 7, 2 },
	{ ICM_ICONGROUP_INFANTRY_BARRACKS, 21, 5, 10, 5 },
	{ ICM_ICONGROUP_INFANTRY_BARRACKS, 17, 10, 14, 12 },
	{ ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 2, 6, 6, 4 },        /* A door, the vehicle, and the exit. */
	{ ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 8, 8, 5, 10 },
	{ ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 5, 11, 11, 7 },      /* The wheels of the vehicle. */
	{ ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 22, 18, 10, 12 },
	{ ICM_ICONGROUP_HEAVY_VEHICLE_FACTORY, 33, 10, 8, 9 },      /* The vehicle. */
	{ ICM_ICONGROUP_BASE_DEFENSE_TURRET, 3, 3, 10, 10 },        /* The pedestals. */
	{ ICM_ICONGROUP_BASE_ROCKET_TURRET, 3, 3, 10, 10 },
};

static bool
VideoA5_IsSolid(enum IconMapEntries group, int x, int y)
{
	for (unsigned int i = 0; i < lengthof(s_solid); i++) {
		if (s_solid[i].group == group
				&& s_solid[i].x <= x && x < s_solid[i].x + s_solid[i].w
				&& s_solid[i].y <= y && y < s_solid[i].y + s_solid[i].h)
			return true;
	}

	return VideoA5_IsPad(group, x, y);
}

/* Take the floor out of one picture of a building.  The floor is olive grey, with dark patches for
 * the shadows of what stands on it, which stay as shadows; the construction yard has gravel.
 * rim: which sides (left, up, right, down) are the outside of the building, where the floor has a lit
 * or dark line along it.  tx, ty: which tile of the building it is.  finished: it is not being built.
 */
static void
VideoA5_OpenIcon(ALLEGRO_LOCKED_REGION *reg, const IconCoord *coord, enum StructureType type, int tx, int ty, const bool rim[4], bool finished)
{
	enum { NOT_FLOOR, FLOOR, DARK_FLOOR };
	const enum IconMapEntries group = g_table_structureInfo_original[type].iconGroup;
	const bool gravel = (type == STRUCTURE_CONSTRUCTION_YARD);
	unsigned char kind[TILE_SIZE][TILE_SIZE];
	bool seen[TILE_SIZE][TILE_SIZE] = { { false } };

	for (int y = 0; y < TILE_SIZE; y++) {
		for (int x = 0; x < TILE_SIZE; x++) {
			const unsigned char *c = (unsigned char *)reg->data + reg->pitch * (coord->sy + y) + 4 * (coord->sx + x);
			const bool outside = (rim[0] && x == 0) || (rim[1] && y == 0) || (rim[2] && x == TILE_SIZE - 1) || (rim[3] && y == TILE_SIZE - 1);
			bool olive = (abs(c[0] - c[1]) <= 4 && c[2] + 8 <= c[0] && c[0] <= 150);
			const bool fleck = (gravel && c[2] < 24 && c[0] > c[1] + 16 && c[0] < 140);

			/* The walls of the palace have the other shades of the floor. */
			if (finished && type == STRUCTURE_PALACE && !outside && c[0] != 101)
				olive = false;

			if (finished && VideoA5_IsSolid(group, TILE_SIZE * tx + x, TILE_SIZE * ty + y))
				olive = false;

			/* The front of a wall, which has a black line under it. */
			if (type == STRUCTURE_WALL && 8 <= y && y < 13) {
				const unsigned char *below = (unsigned char *)reg->data + reg->pitch * (coord->sy + 13) + 4 * (coord->sx + x);

				if (below[3] != 0 && below[0] < 16)
					olive = false;
			}

			kind[y][x] = (c[3] == 0 || !(olive || fleck)) ? NOT_FLOOR : (olive && c[0] < 80 && !outside) ? DARK_FLOOR : FLOOR;
		}
	}

	for (int i = 0; i < TILE_SIZE * TILE_SIZE; i++) {
		int patch[TILE_SIZE * TILE_SIZE];
		int num = 0;
		bool edge = false;

		if (seen[i / TILE_SIZE][i % TILE_SIZE] || kind[i / TILE_SIZE][i % TILE_SIZE] == NOT_FLOOR)
			continue;

		patch[num++] = i;
		seen[i / TILE_SIZE][i % TILE_SIZE] = true;

		for (int j = 0; j < num; j++) {
			static const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };

			for (int d = 0; d < 4; d++) {
				const int x = patch[j] % TILE_SIZE + dx[d], y = patch[j] / TILE_SIZE + dy[d];

				if (x < 0 || y < 0 || x >= TILE_SIZE || y >= TILE_SIZE) {
					edge = true;
				} else if (!seen[y][x] && kind[y][x] != NOT_FLOOR) {
					seen[y][x] = true;
					patch[num++] = y * TILE_SIZE + x;
				}
			}
		}

		/* Specks of the colour are part of the building. */
		if (num < 4 && !edge && !gravel)
			continue;

		for (int j = 0; j < num; j++) {
			const int x = patch[j] % TILE_SIZE, y = patch[j] / TILE_SIZE;
			unsigned char *c = (unsigned char *)reg->data + reg->pitch * (coord->sy + y) + 4 * (coord->sx + x);
			int dark = 0, all = 0;

			for (int v = max(0, y - 1); v <= min(TILE_SIZE - 1, y + 1); v++) {
				for (int u = max(0, x - 1); u <= min(TILE_SIZE - 1, x + 1); u++) {
					dark += (kind[v][u] == DARK_FLOOR);
					all++;
				}
			}

			c[3] = (kind[y][x] == DARK_FLOOR && 2 * dark >= all) ? 255 - 255 * c[0] / 105 : 0;
			c[0] = c[1] = c[2] = 0;
		}
	}
}

static void
VideoA5_OpenBuildingIcons(ALLEGRO_BITMAP *membmp)
{
	ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(membmp, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_READWRITE);
	if (reg == NULL)
		return;

	memset(s_icon_open, 0, sizeof(s_icon_open));

	for (enum StructureType s = STRUCTURE_PALACE; s < STRUCTURE_MAX; s++) {
		const enum IconMapEntries group = g_table_structureInfo_original[s].iconGroup;
		const XYSize *size = &g_table_structure_layoutSize[g_table_structureInfo_original[s].layout];

		if (Structure_IsSlab(s))
			continue;

		for (int i = 0; i < VideoA5_NumIconsInGroup(group); i++) {
			const uint16 iconID = g_iconMap[g_iconMap[group] + i];

			/* First it is being built, then it is rubble, which is see-through already. */
			const int frame = i / (size->width * size->height);

			if (s == STRUCTURE_WALL ? i == 0 : frame == 1)
				continue;

			if (s_icon_open[iconID] || (g_landscapeSpriteID <= iconID && iconID <= g_bloomSpriteID + 1))
				continue;

			s_icon_open[iconID] = true;

			const int tx = i % size->width, ty = i / size->width % size->height;
			const bool wall = (s == STRUCTURE_WALL);
			const bool finished = (frame > 1 || s == STRUCTURE_TURRET || s == STRUCTURE_ROCKET_TURRET);
			const bool rim[4] = { !wall && tx == 0, !wall && ty == 0, !wall && tx == size->width - 1, !wall && ty == size->height - 1 };

			for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
				const IconCoord *coord = &s_icon[iconID][houseID];

				/* Without house colours, they all share one. */
				if (houseID != HOUSE_HARKONNEN && coord->sx == s_icon[iconID][HOUSE_HARKONNEN].sx && coord->sy == s_icon[iconID][HOUSE_HARKONNEN].sy)
					break;

				VideoA5_OpenIcon(reg, coord, s, tx, ty, rim, finished);
			}
		}
	}

	al_unlock_bitmap(membmp);
}

static void
VideoA5_InitIcons(unsigned char *buf)
{
	IconConnectivity *connect = VideoA5_CreateIconConnectivities();
	int x, y;

	x = 1, y = 1;
	for (int i = 0; icon_data[i].group < ICM_ICONGROUP_EOF; i++) {
		VideoA5_ExportIconGroup(icon_data[i].group, icon_data[i].num_common, x, y, &x, &y);
	}

	/* Windtraps.  304..308 in EU v1.07, 310..314 in US v1.0. */
	for (uint16 i = 8; i <= 15; i++) {
		const uint16 iconID = g_iconMap[g_iconMap[ICM_ICONGROUP_WINDTRAP_POWER] + i];

		VideoA5_ExportWindtrapOverlay(buf, iconID, x, y, &x, &y);
	}

	/* Copy buf to memory bitmap. */
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int WINDOW_H = g_widgetProperties[WINDOWID_RENDER_TEXTURE].height;

	VideoA5_SetBitmapFlags(ALLEGRO_MEMORY_BITMAP);
	icon_texture = al_create_bitmap(WINDOW_W, WINDOW_H);
	assert(icon_texture != NULL);

	al_set_target_bitmap(icon_texture);
	al_clear_to_color(al_map_rgba(0, 0, 0, 0));
	VideoA5_CopyBitmap(WINDOW_W, buf, icon_texture, TRANSPARENT_COLOUR_0);

	/* Generate pixellated invalid placement mask things. */
	VideoA5_CreateInvalidPlacementMask(1, 975);

	/* Apply rubble mask for transparent rubble. */
	VideoA5_MaskDebrisTiles(icon_texture);

#if 0
	/* Load external tile sheets. */
	VideoA5_InitExternalTiles("icons16.map", "icons16.png", 16);
	icon_texture32 = VideoA5_InitExternalTiles("icons32.map", "icons32.png", 32);
	icon_texture48 = VideoA5_InitExternalTiles("icons48.map", "icons48.png", 48);
#endif

	icon_texture_open = al_clone_bitmap(icon_texture);
	if (icon_texture_open != NULL) {
		VideoA5_OpenBuildingIcons(icon_texture_open);
		VideoA5_DrawIconPadding(icon_texture_open, connect);
	}

	/* Connect neighbours for interpolation. */
	VideoA5_DrawIconPadding(icon_texture, connect);

	VideoA5_ReadGroundIcons(icon_texture);

#if OUTPUT_TEXTURES
	if (icon_texture != NULL) al_save_bitmap("icons16.png", icon_texture);
	if (icon_texture32 != NULL) al_save_bitmap("icons32.png", icon_texture32);
	if (icon_texture48 != NULL) al_save_bitmap("icons48.png", icon_texture48);
#endif

	VideoA5_SetBitmapFlags(ALLEGRO_VIDEO_BITMAP);

	const int bitmap_flags = al_get_new_bitmap_flags();
	al_set_new_bitmap_flags(bitmap_flags & ~ALLEGRO_NO_PRESERVE_TEXTURE);

	icon_texture = VideoA5_ConvertToVideoBitmap(icon_texture);
	if (icon_texture_open != NULL)
		icon_texture_open = VideoA5_ConvertToVideoBitmap(icon_texture_open);
	assert(icon_texture != NULL);

	if (icon_texture32 != NULL)
		icon_texture32 = VideoA5_ConvertToVideoBitmap(icon_texture32);

	if (icon_texture48 != NULL)
		icon_texture48 = VideoA5_ConvertToVideoBitmap(icon_texture48);

	al_set_new_bitmap_flags(bitmap_flags);
	free(connect);
}

void
VideoA5_DrawIcon(uint16 iconID, enum HouseType houseID, int x, int y)
{
	assert(iconID < ICONID_MAX);
	assert(houseID < HOUSE_NEUTRAL);

	const IconCoord *coord = &s_icon[iconID][houseID];
	assert(coord->sx != 0 && coord->sy != 0);

	/* Windtraps need special overlay. */
	const bool is_windtrap = (g_iconMap[g_iconMap[ICM_ICONGROUP_WINDTRAP_POWER] + 8] <= iconID && iconID <= g_iconMap[g_iconMap[ICM_ICONGROUP_WINDTRAP_POWER] + 15]);
	const IconCoord *overlay = NULL;

	if (is_windtrap) {
		uint16 overlayID = ICONID_MAX - (iconID - g_iconMap[g_iconMap[ICM_ICONGROUP_WINDTRAP_POWER] + 8]) - 1;
		overlay = &s_icon[overlayID][HOUSE_HARKONNEN];
	}

	const float scalex = g_screenDiv[SCREENDIV_VIEWPORT].scalex;
	if (2.99f <= scalex
			&& icon_texture48 != NULL && coord->sx48 != 0 && coord->sy48 != 0) {
		al_draw_scaled_bitmap(icon_texture48, coord->sx48, coord->sy48, 48, 48, x, y, TILE_SIZE, TILE_SIZE, 0);

		if (overlay) {
			al_draw_tinted_scaled_bitmap(icon_texture48, paltoRGB[WINDTRAP_COLOUR],
					overlay->sx48, overlay->sy48, 48, 48, x, y, TILE_SIZE, TILE_SIZE, 0);
		}
	} else if (1.99f <= scalex && scalex <= 2.01f
			&& icon_texture32 != NULL && coord->sx32 != 0 && coord->sy32 != 0) {
		al_draw_scaled_bitmap(icon_texture32, coord->sx32, coord->sy32, 32, 32, x, y, TILE_SIZE, TILE_SIZE, 0);

		if (overlay) {
			al_draw_tinted_scaled_bitmap(icon_texture32, paltoRGB[WINDTRAP_COLOUR],
					overlay->sx32, overlay->sy32, 32, 32, x, y, TILE_SIZE, TILE_SIZE, 0);
		}
	} else {
		al_draw_bitmap_region(icon_texture, coord->sx, coord->sy, TILE_SIZE, TILE_SIZE, x, y, 0);

		if (overlay) {
			al_draw_tinted_bitmap_region(icon_texture, paltoRGB[WINDTRAP_COLOUR],
					overlay->sx, overlay->sy, TILE_SIZE, TILE_SIZE, x, y, 0);
		}
	}
}

/* Is there a picture of this icon without its floor? */
bool
VideoA5_IconIsOpen(uint16 iconID)
{
	return icon_texture_open != NULL && iconID < ICONID_MAX && s_icon_open[iconID];
}

/* A part of a building without its floor, so that what is under it shows. */
void
VideoA5_DrawOpenIcon(uint16 iconID, enum HouseType houseID, int x, int y)
{
	const IconCoord *coord = &s_icon[iconID][houseID];
	const int windtrap = iconID - g_iconMap[g_iconMap[ICM_ICONGROUP_WINDTRAP_POWER] + 8];

	al_draw_bitmap_region(icon_texture_open, coord->sx, coord->sy, TILE_SIZE, TILE_SIZE, x, y, 0);

	/* Windtraps need special overlay. */
	if (0 <= windtrap && iconID <= g_iconMap[g_iconMap[ICM_ICONGROUP_WINDTRAP_POWER] + 15]) {
		const IconCoord *overlay = &s_icon[ICONID_MAX - windtrap - 1][HOUSE_HARKONNEN];

		al_draw_tinted_bitmap_region(icon_texture, paltoRGB[WINDTRAP_COLOUR],
				overlay->sx, overlay->sy, TILE_SIZE, TILE_SIZE, x, y, 0);
	}
}

void
VideoA5_DrawIconAlpha(uint16 iconID, int x, int y, unsigned char alpha)
{
	assert(iconID < ICONID_MAX);

	const IconCoord *coord = &s_icon[iconID][HOUSE_HARKONNEN];
	assert(coord->sx != 0 && coord->sy != 0);

	ALLEGRO_COLOR tint = al_map_rgba(0, 0, 0, alpha);

	al_draw_tinted_bitmap_region(icon_texture, tint,
			coord->sx, coord->sy, TILE_SIZE, TILE_SIZE, x, y, 0);
}

void
VideoA5_DrawRectCross(int x1, int y1, int w, int h, unsigned char c)
{
	/* sx[((h - 1) << 2) | w] -> int. 1 <= w, h <= 3 */
	const int sx[] = {
		0,  1,  18,   0, /* h = 1 */
		0, 51,  68, 134, /* h = 2 */
		0,  0, 101, 183, /* h = 3 */
	};

	if (enhancement_high_res_overlays || w >= 4 || h >= 4) {
		const int x2 = x1 + (w * TILE_SIZE) - 1;
		const int y2 = y1 + (h * TILE_SIZE) - 1;

		Prim_Rect_i(x1, y1, x2, y2, c);
		Prim_Line(x1 + 0.33f, y1 + 0.33f, x2 + 0.66f, y2 + 0.66f, c, 0.75f);
		Prim_Line(x2 + 0.66f, y1 + 0.33f, x1 + 0.33f, y2 + 0.66f, c, 0.75f);
	} else {
		const int idx = ((h - 1) << 2) | w;

		al_draw_tinted_bitmap_region(icon_texture, paltoRGB[c],
				sx[idx], 975, w * TILE_SIZE, h * TILE_SIZE, x1, y1, 0);
	}
}

/*--------------------------------------------------------------*/

static ALLEGRO_BITMAP *
VideoA5_ExportShape(enum ShapeID shapeID, int x, int y, int row_h,
		int *retx, int *rety, int *ret_row_h, unsigned char *remap)
{
	ALLEGRO_BITMAP *dest = al_get_target_bitmap();
	const int TEXTURE_W = al_get_bitmap_width(dest);
	const int TEXTURE_H = al_get_bitmap_height(dest);
	const int w = Shape_Width(shapeID);
	const int h = Shape_Height(shapeID);

	ALLEGRO_BITMAP *bmp;

	VideoA5_GetNextXY(TEXTURE_W, TEXTURE_H, x, y, w, h, row_h, &x, &y);
	GUI_DrawSprite_(SCREEN_0, g_sprites[shapeID], x, y, WINDOWID_RENDER_TEXTURE, 0x100, remap, 1);

	bmp = al_create_sub_bitmap(dest, x, y, w, h);
	assert(bmp != NULL);

	*retx = x + w + 1;
	*rety = y;
	*ret_row_h = (x <= 1) ? h : max(row_h, h);
	return bmp;
}

static ALLEGRO_BITMAP *
VideoA5_ExportCheckBox(bool checked, int x, int y, int row_h, int *retx, int *rety, int *ret_row_h)
{
	ALLEGRO_BITMAP *dest = al_get_target_bitmap();
	const int TEXTURE_W = al_get_bitmap_width(dest);
	const int TEXTURE_H = al_get_bitmap_height(dest);
	const int w = 9;
	const int h = 9;

	ALLEGRO_BITMAP *bmp;

	VideoA5_GetNextXY(TEXTURE_W, TEXTURE_H, x, y, w, h, row_h, &x, &y);

	uint8 color = 31;
	Prim_Rect_i(x, y, x + 8, y + 8, color);
	if (checked) {
		Prim_Line(x + 2.01f, y + 2.01f, x + 6.99f, y + 6.99f, color, 1.0f);
		Prim_Line(x + 6.99f, y + 2.01f, x + 2.01f, y + 6.99f, color, 1.0f);
	}

	bmp = al_create_sub_bitmap(dest, x, y, w, h);
	assert(bmp != NULL);

	*retx = x + w + 1;
	*rety = y;
	*ret_row_h = (x <= 1) ? h : max(row_h, h);
	return bmp;
}

static void
VideoA5_InitShapeCHOAMButtons(unsigned char *buf, int y1)
{
	const struct {
		int sx, dx;
		size_t w;
	} cmd[] = {
	//	{ 544 +  4,   4 +  2,  8 }, /* S  from SEND ORDER. */
	//	{   4 + 26,   4 + 10,  6 }, /* S  from RESUME GAME. */
	//	{ 256 + 41,   4 + 16, 16 }, /* TA from MENTAT. */
	//	{   4 + 87,   4 + 32,  8 }, /* A  from RESUME GAME. */
	//	{ 544 +101,   4 + 40,  9 }, /* R  from SEND ORDER. */
	//	{ 128 + 33,   4 + 49,  2 }, /*    from BUILD THIS */
	//	{ 256 + 64,   4 + 51, 12 }, /* T  from MENTAT. */
	//	{   4 + 68,   4 + 63, 49 }, /* GAME */

		{ 128 + 96, 128 + 90, 15 }, /* S  from BUILD THIS */
		{ 128 + 23, 128 + 80, 10 }, /* U  from BUILD THIS */
		{ 352 + 16, 128 + 21, 10 }, /* P  from OPTIONS. */
		{ 544 + 66, 128 + 31, 16 }, /* R  from SEND ORDER. */
		{ 448 + 67, 128 + 47,  6 }, /* E  from INVOICE */
		{ 448 + 28, 128 + 53,  9 }, /* V  from INVOICE */
		{ 448 +  7, 128 + 62,  8 }, /* I  from INVOICE */
		{ 352 + 42, 128 + 70,  4 }, /* IO from OPTIONS */
		{ 448 + 41, 128 + 74,  6 }, /* O  from INVOICE */

	//	{ 128 +  2,   4 +112,  5 }, /* Fill right of START GAME */
		{ 128 +100, 128 + 12,  9 }, /* Fill left of PREVIOUS */
	};

	const int y2 = y1 + 17;
	const int h = 11;

	/* Create a "previous" button from other CHOAM buttons.
	 * The invoice button has 6 pixels of blank to the left.
	 * Avoid using French buttons.
	 */
	Sprites_InitCHOAM("BTTN.ENG", "CHOAM.ENG");
	GUI_DrawSprite_(0, g_sprites[SHAPE_RESUME_GAME + 0], 4, y1, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_RESUME_GAME + 1], 4, y2, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_BUILD_THIS + 0], 128, y1, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_BUILD_THIS + 1], 128, y2, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_MENTAT + 0], 256, y1, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_MENTAT + 1], 256, y2, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_OPTIONS + 0], 352, y1, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_OPTIONS + 1], 352, y2, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_INVOICE + 0], 448 - 6, y1, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_INVOICE + 1], 448 - 6, y2, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_SEND_ORDER + 0], 544, y1, WINDOWID_RENDER_TEXTURE, 0);
	GUI_DrawSprite_(0, g_sprites[SHAPE_SEND_ORDER + 1], 544, y2, WINDOWID_RENDER_TEXTURE, 0);

	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	unsigned char *row1 = &buf[WINDOW_W * (y1 + 2)];
	unsigned char *row2 = &buf[WINDOW_W * (y2 + 2)];

	for (int i = 0; i < h; i++) {
		for (unsigned int c = 0; c < lengthof(cmd); c++) {
			memmove(row1 + cmd[c].dx, row1 + cmd[c].sx, cmd[c].w);
			memmove(row2 + cmd[c].dx, row2 + cmd[c].sx, cmd[c].w);
		}

		row1 += WINDOW_W;
		row2 += WINDOW_W;
	}

#if 0
	s_shape[SHAPE_SEND_ORDER + 0][HOUSE_HARKONNEN] = al_create_sub_bitmap(shape_texture, 4, y1, 120, 16);
	s_shape[SHAPE_SEND_ORDER + 1][HOUSE_HARKONNEN] = al_create_sub_bitmap(shape_texture, 4, y2, 120, 16);
	assert(s_shape[SHAPE_SEND_ORDER + 0][HOUSE_HARKONNEN] != NULL);
	assert(s_shape[SHAPE_SEND_ORDER + 1][HOUSE_HARKONNEN] != NULL);
#endif

	s_shape[SHAPE_RESUME_GAME + 0][HOUSE_HARKONNEN] = al_create_sub_bitmap(shape_texture, 128, y1, 120, 16);
	s_shape[SHAPE_RESUME_GAME + 1][HOUSE_HARKONNEN] = al_create_sub_bitmap(shape_texture, 128, y2, 120, 16);
	assert(s_shape[SHAPE_RESUME_GAME + 0][HOUSE_HARKONNEN] != NULL);
	assert(s_shape[SHAPE_RESUME_GAME + 1][HOUSE_HARKONNEN] != NULL);

	for (enum HouseType houseID = HOUSE_HARKONNEN + 1; houseID < HOUSE_NEUTRAL; houseID++) {
	//	s_shape[SHAPE_SEND_ORDER  + 0][houseID] = s_shape[SHAPE_SEND_ORDER  + 0][HOUSE_HARKONNEN];
	//	s_shape[SHAPE_SEND_ORDER  + 1][houseID] = s_shape[SHAPE_SEND_ORDER  + 1][HOUSE_HARKONNEN];
		s_shape[SHAPE_RESUME_GAME + 0][houseID] = s_shape[SHAPE_RESUME_GAME + 0][HOUSE_HARKONNEN];
		s_shape[SHAPE_RESUME_GAME + 1][houseID] = s_shape[SHAPE_RESUME_GAME + 1][HOUSE_HARKONNEN];
	}
}

/* Check Sprites_Init. */
static const struct {
	int start, end;
	bool remap;
} shape_data[] = {
	{   0,   6, false }, /* MOUSE.SHP */
	{  12, 110, false }, /* SHAPES.SHP */
	{   7,  11,  true }, /* BTTN */
	/*355, 372,  true */ /* CHOAM */
	{ 111, 140,  true }, /* UNITS2.SHP */
	{ 141, 150, false }, /* UNITS2.SHP: sonic tank turret, launcher turret */
	{ 151, 161, false }, /* UNITS1.SHP */
	{ 162, 167,  true }, /* UNITS1.SHP: tanks */
	{ 168, 207, false }, /* UNITS1.SHP */
	{ 208, 212,  true }, /* UNITS1.SHP: deviator gas */
	{ 213, 237, false }, /* UNITS1.SHP */
	{ 238, 257,  true }, /* UNITS.SHP: quad .. mcv */
	{ 258, 282, false }, /* UNITS.SHP: rockets */
	{ 283, 300,  true }, /* UNITS.SHP: carryall .. frigate */
	{ 301, 354,  true }, /* UNITS.SHP: saboteur .. landed ornithoper */
	{ 373, 386, false }, /* MENTAT */
	{ 525, 526, false }, /* SHAPE_CHECKBOX_OFF and SHAPE_CHECKBOX_ON */

	{  -2,   0, false },
	{ 477, 504,  true }, /* PIECES.SHP */
	{ 505, 513, false }, /* ARROWS.SHP */

	{  -1,   0, false }
};

static void
VideoA5_InitShapes(unsigned char *buf)
{
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int WINDOW_H = g_widgetProperties[WINDOWID_RENDER_TEXTURE].height;

	int x = 0, y = 0, row_h = 0;
	unsigned char greymap[256];

	uint8 fileID = File_Open("GRAYRMAP.TBL", FILE_MODE_READ);
	assert(fileID != FILE_INVALID);

	File_Read(fileID, greymap, 256);
	File_Close(fileID);

	/* Use colour 12 for black, colour 0 is transparent. */
	for (int i = 0; i < 256; i++) {
		if (greymap[i] == 0)
			greymap[i] = 12;
	}

	al_set_target_bitmap(shape_texture);
	al_clear_to_color(al_map_rgba(0, 0, 0, 0));

	for (int group = 0; shape_data[group].start != -1; group++) {
		if (shape_data[group].start == -2) {
			VideoA5_InitShapeCHOAMButtons(buf, y + row_h + 1);
			VideoA5_CopyBitmap(WINDOW_W, buf, shape_texture, SKIP_COLOUR_0);
			memset(buf, 0, WINDOW_W * WINDOW_H);

			al_set_target_bitmap(region_texture);
			x = 0, y = 0, row_h = 0;
			continue;
		}

		for (enum HouseType houseID = HOUSE_HARKONNEN; houseID < HOUSE_NEUTRAL; houseID++) {
			if (shape_data[group].start == SHAPE_DEVIATOR_GAS_CLOUD) {
				GUI_Palette_CreateRemapDeviatorGas(houseID);
			} else {
				GUI_Palette_CreateRemap(houseID);
			}

			for (uint16 shapeID = shape_data[group].start; shapeID <= shape_data[group].end; shapeID++) {
				assert(shapeID < SHAPEID_MAX);

				if ((shape_data[group].remap) || (houseID == HOUSE_HARKONNEN)) {
					if (shapeID == SHAPE_RADIO_BUTTON_OFF || shapeID == SHAPE_RADIO_BUTTON_ON) {
						const uint8 backup = g_remap[RADIO_BUTTON_BACKGROUND_COLOUR];
						g_remap[RADIO_BUTTON_BACKGROUND_COLOUR] = 0;

						s_shape[shapeID][houseID] = VideoA5_ExportShape(shapeID, x, y, row_h, &x, &y, &row_h, g_remap);

						g_remap[RADIO_BUTTON_BACKGROUND_COLOUR] = backup;
					} else if ((shapeID == SHAPE_CHECKBOX_OFF) || (shapeID == SHAPE_CHECKBOX_ON)) {
						bool checked = (shapeID == SHAPE_CHECKBOX_ON);
						s_shape[shapeID][houseID] = VideoA5_ExportCheckBox(checked, x, y, row_h, &x, &y, &row_h);
					} else {
						s_shape[shapeID][houseID] = VideoA5_ExportShape(shapeID, x, y, row_h, &x, &y, &row_h, g_remap);
					}

					if (SHAPE_CONCRETE_SLAB <= shapeID && shapeID <= SHAPE_SANDWORM) {
						const enum ShapeID greyID = SHAPE_CONCRETE_SLAB_GREY + (shapeID - SHAPE_CONCRETE_SLAB);
						s_shape[greyID][houseID] = VideoA5_ExportShape(shapeID, x, y, row_h, &x, &y, &row_h, greymap);
					}
				} else {
					s_shape[shapeID][houseID] = s_shape[shapeID][HOUSE_HARKONNEN];
				}
			}
		}
	}

	for (int shapeID = SHAPE_ARROW; shapeID <= SHAPE_ARROW_FINAL; shapeID++) {
		const int tintID = SHAPE_ARROW_TINT + 5 * (shapeID - SHAPE_ARROW);
		const int w = Shape_Width(shapeID);
		const int h = Shape_Height(shapeID);

		VideoA5_GetNextXY(WINDOW_W, WINDOW_H, x, y, 5 * w, h, row_h, &x, &y);
		GUI_DrawSprite_(SCREEN_0, g_sprites[shapeID], x, y, WINDOWID_RENDER_TEXTURE, 0);

		for (int i = 4; i >= 0; i--) {
			const int c = (i == 0) ? STRATEGIC_MAP_ARROW_EDGE_COLOUR : (STRATEGIC_MAP_ARROW_COLOUR + i - 1);
			assert(s_shape[tintID + i][0] == NULL);

			s_shape[tintID + i][0] = al_create_sub_bitmap(region_texture, x + i * w, y, w, h);
			assert(s_shape[tintID + i][0] != NULL);

			VideoA5_CreateWhiteMaskIndexed(buf, WINDOW_W, x, y, x + i * w, y, w, h, c);
		}

		x += 5 * w + 1;
		row_h = max(row_h, h);
	}

	VideoA5_CopyBitmap(WINDOW_W, buf, region_texture, TRANSPARENT_COLOUR_0);

#if OUTPUT_TEXTURES
	al_save_bitmap("regions.png", region_texture);
	al_save_bitmap("shapes.png", shape_texture);
#endif
}

#if 0
/* Requires read/write to texture, separate alpha blending. */
static void
VideoA5_DrawBlur_SeparateBlender(ALLEGRO_BITMAP *brush, int x, int y, int blurx)
{
	ALLEGRO_BITMAP *old_target = al_get_target_bitmap();
	const int w = al_get_bitmap_width(brush);
	const int h = al_get_bitmap_height(brush);

	VideoA5_ResizeScratchBitmap(w, h);
	al_set_target_bitmap(scratch);
	Viewport_RenderBrush(x + blurx, y);

	al_set_target_bitmap(brush);
	al_set_separate_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO, ALLEGRO_DEST_MINUS_SRC, ALLEGRO_ZERO, ALLEGRO_ONE);
	al_draw_bitmap_region(scratch, 0, 0, w, h, 0, 0, 0);

	al_set_target_bitmap(old_target);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
	al_draw_bitmap(brush, x, y, 0);
}
#endif

#if 0
/* Requires read/write to texture, DEST_MINUS_SRC blender.
 * Requires INVERTED masks (0x00000000 in the centre, 0xFFFFFFFF around).
 */
static void
VideoA5_DrawBlur_DestMinusSrc(ALLEGRO_BITMAP *brush, int x, int y, int blurx)
{
	ALLEGRO_BITMAP *old_target = al_get_target_bitmap();
	const int w = al_get_bitmap_width(brush);
	const int h = al_get_bitmap_height(brush);

	VideoA5_ResizeScratchBitmap(w, h);
	al_set_target_bitmap(scratch);
	Viewport_RenderBrush(x + blurx, y);

	al_set_blender(ALLEGRO_DEST_MINUS_SRC, ALLEGRO_ONE, ALLEGRO_ONE);
	al_draw_bitmap(brush, 0.0f, 0.0f, 0);

	al_set_target_bitmap(old_target);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
	al_draw_bitmap_region(scratch, 0.0f, 0.0f, w, h, x, y, 0);
}
#endif

#if 1
/* Requires OpenGL, stencil buffer. */
static void
VideoA5_DrawBlur_GLStencil(ALLEGRO_BITMAP *brush, int x, int y, int blurx)
{
	/* Draw brush onto stencil buffer. */
	glClear(GL_STENCIL_BUFFER_BIT);
	glEnable(GL_ALPHA_TEST);
	glEnable(GL_STENCIL_TEST);
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
	glAlphaFunc(GL_GREATER, 0.5f);
	glStencilFunc(GL_ALWAYS, 0x1, 0x1);
	glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

	al_draw_bitmap(brush, x, y, 0);

	/* Stencil is 1 where we should draw. */
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glAlphaFunc(GL_ALWAYS, 0);
	glStencilFunc(GL_EQUAL, 0x1, 0x1);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);

	Viewport_RenderBrush(x + blurx, y, blurx);

	glDisable(GL_ALPHA_TEST);
	glDisable(GL_STENCIL_TEST);
}
#endif

#ifdef ALLEGRO_WINDOWS
/* Requires Direct3D, stencil buffer. */
static void
VideoA5_DrawBlur_D3DStencil(ALLEGRO_BITMAP *brush, int x, int y, int blurx)
{
	LPDIRECT3DDEVICE9 pDevice = al_get_d3d_device(display);

	IDirect3DDevice9_Clear(pDevice, 0, NULL, D3DCLEAR_STENCIL, 0, 0, 0);                /* glClear(GL_STENCIL_BUFFER_BIT); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_ALPHATESTENABLE, TRUE);              /* glEnable(GL_ALPHA_TEST); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILENABLE, TRUE);                /* glEnable(GL_STENCIL_TEST); */ /* ?glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_ALPHAFUNC, D3DCMP_GREATER);          /* glAlphaFunc(GL_GREATER, 0.5f); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_ALPHAREF, (DWORD)128);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFUNC, D3DCMP_ALWAYS);         /* glStencilFunc(GL_ALWAYS, 0x1, 0x1); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);     /* glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);

	al_draw_bitmap(brush, x, y, 0);

	/* ?glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_ALPHAFUNC, D3DCMP_ALWAYS);           /* glAlphaFunc(GL_ALWAYS, 0); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILFUNC, D3DCMP_EQUAL);          /* glStencilFunc(GL_EQUAL, 0x1, 0x1); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILREF, 1);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILMASK, 1);
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);     /* glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP); */

	Viewport_RenderBrush(x + blurx, y, blurx);

	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_ALPHATESTENABLE, FALSE);             /* glDisable(GL_ALPHA_TEST); */
	IDirect3DDevice9_SetRenderState(pDevice, D3DRS_STENCILENABLE, FALSE);               /* glDisable(GL_STENCIL_TEST); */
}
#endif

void
VideoA5_DrawShape(enum ShapeID shapeID, enum HouseType houseID, int x, int y, int flags)
{
	assert(shapeID < SHAPEID_MAX);
	assert(houseID < HOUSE_NEUTRAL);
	assert(s_shape[shapeID][houseID] != NULL);

	int al_flags = 0;

	if (flags & 0x01) al_flags |= ALLEGRO_FLIP_HORIZONTAL;
	if (flags & 0x02) al_flags |= ALLEGRO_FLIP_VERTICAL;

	if ((flags & 0x300) == 0x100) {
		/* Highlight. */
		al_draw_bitmap(s_shape[shapeID][houseID], x, y, al_flags);

		al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
		al_draw_bitmap(s_shape[shapeID][houseID], x, y, al_flags);
		al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);
	} else if ((flags & 0x300) == 0x200) {
		/* Blur tile (sandworm, sonic wave). */
		const int s_variable_60[8] = {1, 3, 2, 5, 4, 3, 2, 1};
		const int effect = (flags >> 4) & 0x7;

		ALLEGRO_BITMAP *brush = s_shape[shapeID][houseID];

		switch (g_graphics_driver) {
			case GRAPHICS_DRIVER_OPENGL:
				VideoA5_DrawBlur_GLStencil(brush, x, y, s_variable_60[effect]);
				break;

#ifdef ALLEGRO_WINDOWS
			case GRAPHICS_DRIVER_DIRECT3D:
				VideoA5_DrawBlur_D3DStencil(brush, x, y, s_variable_60[effect]);
				break;
#endif

			default:
				/* VideoA5_DrawBlur_SeparateBlender(brush, x, y, s_variable_60[effect]); */
				/* VideoA5_DrawBlur_DestMinusSrc(brush, x, y, s_variable_60[effect]); */
				break;
		}
	} else if ((flags & 0x300) == 0x300) {
		/* Shadow. */
		ALLEGRO_COLOR tint = al_map_rgba(0, 0, 0, flags & 0xF0);
		al_draw_tinted_bitmap(s_shape[shapeID][houseID], tint, x, y, al_flags);
	} else {
		/* Normal. */
		al_draw_bitmap(s_shape[shapeID][houseID], x, y, al_flags);
	}
}

/* Turned about x, y, which is the point of the shape dx, dy from its middle.  The flags flip it first. */
void
VideoA5_DrawShapeRotateAbout(enum ShapeID shapeID, enum HouseType houseID, float x, float y, float orient256, float dx, float dy, int flags)
{
	ALLEGRO_BITMAP *bmp = s_shape[shapeID][houseID];
	assert(bmp != NULL);

	const int w = al_get_bitmap_width(bmp), h = al_get_bitmap_height(bmp);

	/* Half a pixel for odd sizes, so that north is where Shape_DrawRemap would put it. */
	al_draw_rotated_bitmap(bmp, w / 2.0f + dx, h / 2.0f + dy,
			x + (w & 1) * 0.5f, y + (h & 1) * 0.5f, 2.0f * ALLEGRO_PI * orient256 / 256.0f, flags);
}

void
VideoA5_DrawShapeRotate(enum ShapeID shapeID, enum HouseType houseID, int x, int y, int orient256, int flags)
{
	ALLEGRO_BITMAP *bmp = s_shape[shapeID][houseID];
	assert(shapeID < SHAPEID_MAX);
	assert(houseID < HOUSE_NEUTRAL);
	assert(bmp != NULL);
	assert((flags & 0x300) != 0x100);
	assert((flags & 0x300) != 0x200);

	const float cx = al_get_bitmap_width(bmp) / 2.0f;
	const float cy = al_get_bitmap_height(bmp) / 2.0f;
	const float angle = 2.0f * ALLEGRO_PI * orient256 / 256.0f;
	const int al_flags = (flags & 0x3);

	if ((flags & 0x300) == 0x300) {
		ALLEGRO_COLOR tint = al_map_rgba(0, 0, 0, flags & 0xF0);
		al_draw_tinted_rotated_bitmap(bmp, tint, cx, cy, x, y, angle, al_flags);
	} else {
		al_draw_rotated_bitmap(bmp, cx, cy, x, y, angle, al_flags);
	}
}

void
VideoA5_DrawShapeScale(enum ShapeID shapeID, int x, int y, int w, int h, int flags)
{
	assert(shapeID < SHAPEID_MAX);

	ALLEGRO_BITMAP *bmp = s_shape[shapeID][HOUSE_HARKONNEN];
	assert(bmp != NULL);

	al_draw_scaled_bitmap(bmp, 0, 0, al_get_bitmap_width(bmp), al_get_bitmap_height(bmp), x, y, w, h, flags);
}

void
VideoA5_DrawShapeGrey(enum ShapeID shapeID, int x, int y, int flags)
{
	const enum ShapeID greyID = SHAPE_CONCRETE_SLAB_GREY + (shapeID - SHAPE_CONCRETE_SLAB);
	assert(SHAPE_CONCRETE_SLAB <= shapeID && shapeID <= SHAPE_SANDWORM);
	assert(s_shape[greyID][HOUSE_HARKONNEN] != NULL);

	al_draw_bitmap(s_shape[greyID][HOUSE_HARKONNEN], x, y, flags);
}

void
VideoA5_DrawShapeGreyScale(enum ShapeID shapeID, int x, int y, int w, int h, int flags)
{
	const enum ShapeID greyID = SHAPE_CONCRETE_SLAB_GREY + (shapeID - SHAPE_CONCRETE_SLAB);
	assert(SHAPE_CONCRETE_SLAB <= shapeID && shapeID <= SHAPE_SANDWORM);

	ALLEGRO_BITMAP *bmp = s_shape[greyID][HOUSE_HARKONNEN];
	assert(bmp != NULL);

	al_draw_scaled_bitmap(bmp, 0, 0, al_get_bitmap_width(bmp), al_get_bitmap_height(bmp), x, y, w, h, flags);
}

void
VideoA5_DrawShapeTint(enum ShapeID shapeID, int x, int y, unsigned char c, int flags)
{
	assert(shapeID < SHAPEID_MAX);
	assert(s_shape[shapeID][HOUSE_HARKONNEN] != NULL);

	al_draw_tinted_bitmap(s_shape[shapeID][HOUSE_HARKONNEN], paltoRGB[c], x, y, flags);
}

FadeInAux *
Video_InitFadeInShape(enum ShapeID shapeID, enum HouseType houseID, int x, int y)
{
	assert(shapeID < SHAPEID_MAX);
	assert(houseID < HOUSE_NEUTRAL);
	assert(s_shape[shapeID][houseID] != NULL);

	ALLEGRO_BITMAP *src = s_shape[shapeID][houseID];

	FadeInAux *aux = VideoA5_InitFadeInSprite(src, x, y, al_get_bitmap_width(src), al_get_bitmap_height(src), true);

	if (SHAPE_MAP_PIECE < shapeID && shapeID <= SHAPE_MAP_PIECE + STRATEGIC_MAP_MAX_REGIONS) {
		aux->region = shapeID - SHAPE_MAP_PIECE;
		aux->houseID = houseID;
	}

	return aux;
}

/*--------------------------------------------------------------*/

static int
VideoA5_FontIndex(const Font *font, const uint8 *pal)
{
	if (font == g_fontNew6p) {
		/* 4 colour font. */
		if (memcmp(pal+2, font_palette[0]+2, 2) == 0) return 0;
		if (memcmp(pal+2, font_palette[1]+2, 2) == 0) return 1;
		if (memcmp(pal+2, font_palette[2]+2, 2) == 0) return 2;
	} else if (font == g_fontNew8p) {
		/* 4 colour font. */
		if (memcmp(pal+2, font_palette[0]+2, 2) == 0) return 3;
		if (memcmp(pal+2, font_palette[1]+2, 2) == 0) return 4;
		if (memcmp(pal+2, font_palette[2]+2, 2) == 0) return 5;
	} else {
		/* 7 colour font. */
		assert(font == g_fontIntro);
		if (memcmp(pal+2, font_palette[0]+2, 5) == 0) return 6;
		if (memcmp(pal+2, font_palette[3]+2, 5) == 0) return 7;
	}

#if 0
	{
		const char *name =
			(font == g_fontNew6p) ? "New6p" :
			(font == g_fontNew8p) ? "New8p" : "Intro";

		const int end = (font == g_fontIntro) ? 7 : 4;

		fprintf(stderr, "Untreated palette for font g_font%s\n  { 0x00, 0xFF", name);

		for (int i = 2; i < end; i++)
			fprintf(stderr, ", 0x%02x", pal[i]);

		for (int i = end; i < 8; i++)
			fprintf(stderr, ", 0x00");

		fprintf(stderr, " },\n");
		exit(1);
	}
#else
	return 0;
#endif
}

static void
VideoA5_ExportFont(Font *font, const uint8 *pal, int y, int *rety)
{
	const int WINDOW_W = 512;
	const int WINDOW_H = 1024;

	int x = 0;

	Font_Select(font);
	GUI_InitColors(pal, 0, 15);

	for (int c = 0; c < 256; c++) {
		if ((c < font->count) && (font->chars[c].data != NULL)) {
			/* Image width is Font_GetCharWidth(c) + 1. */
			const int w = Font_GetCharWidth(c) + 1;

			VideoA5_GetNextXY(WINDOW_W, WINDOW_H, x, y, w, font->height, font->height, &x, &y);
			GUI_DrawChar_(c, x, y);

			x += w + 1;
		}
	}

	*rety = y + font->height + 1;
}

static void
VideoA5_CreateFontCharacters(Font *font, const uint8 *pal, int y, int *rety)
{
	const int WINDOW_W = 512;
	const int WINDOW_H = 1024;
	const int fnt = VideoA5_FontIndex(font, pal);

	int x = 0;

	Font_Select(font);

	for (int c = 0; c < 256; c++) {
		if ((c < font->count) && (font->chars[c].data != NULL)) {
			/* Image width is Font_GetCharWidth(c) + 1. */
			const int w = Font_GetCharWidth(c) + 1;

			VideoA5_GetNextXY(WINDOW_W, WINDOW_H, x, y, w, font->height, font->height, &x, &y);
			s_font[fnt][c] = al_create_sub_bitmap(interface_texture, x, y, w, font->height);
			assert(s_font[fnt][c] != NULL);

			x += w + 1;
		}
	}

	*rety = y + font->height + 1;
}

static void
VideoA5_InitFonts(unsigned char *buf)
{
	int y = 512;

	if (buf != NULL) {
		const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;

		/* Phase 1: draw the characters into interface_texture, which
		 * is a memory bitmap.
		 */
		VideoA5_ExportFont(g_fontNew6p, font_palette[0], y, &y);
		VideoA5_ExportFont(g_fontNew6p, font_palette[1], y, &y);
		VideoA5_ExportFont(g_fontNew6p, font_palette[2], y, &y);
		VideoA5_ExportFont(g_fontNew8p, font_palette[0], y, &y);
		VideoA5_ExportFont(g_fontNew8p, font_palette[1], y, &y);
		VideoA5_ExportFont(g_fontNew8p, font_palette[2], y, &y);
		VideoA5_ExportFont(g_fontIntro, font_palette[0], y, &y);
		VideoA5_ExportFont(g_fontIntro, font_palette[3], y, &y);

		VideoA5_CopyBitmap(WINDOW_W, buf, interface_texture, SKIP_COLOUR_0);
	} else {
		/* Phase 2: create subbitmaps for each character, after
		 * interface_texture converted into video bitmap.
		 */
		VideoA5_CreateFontCharacters(g_fontNew6p, font_palette[0], y, &y);
		VideoA5_CreateFontCharacters(g_fontNew6p, font_palette[1], y, &y);
		VideoA5_CreateFontCharacters(g_fontNew6p, font_palette[2], y, &y);
		VideoA5_CreateFontCharacters(g_fontNew8p, font_palette[0], y, &y);
		VideoA5_CreateFontCharacters(g_fontNew8p, font_palette[1], y, &y);
		VideoA5_CreateFontCharacters(g_fontNew8p, font_palette[2], y, &y);
		VideoA5_CreateFontCharacters(g_fontIntro, font_palette[0], y, &y);
		VideoA5_CreateFontCharacters(g_fontIntro, font_palette[3], y, &y);
	}
}

void
VideoA5_DrawChar(unsigned char c, const uint8 *pal, int x, int y)
{
	const int fnt = VideoA5_FontIndex(g_fontCurrent, pal);
	const ALLEGRO_COLOR fg = paltoRGB[pal[1]];

	if (s_font[fnt][c] != NULL)
		al_draw_tinted_bitmap(s_font[fnt][c], fg, x, y, 0);
}

void
VideoA5_DrawCharAlpha(unsigned char c, const uint8 *pal, int x, int y, unsigned char alpha)
{
	const int fnt = VideoA5_FontIndex(g_fontCurrent, pal);
	const ALLEGRO_COLOR tint
		= al_map_rgba(
				paletteRGB[3 * pal[1] + 0],
				paletteRGB[3 * pal[1] + 1],
				paletteRGB[3 * pal[1] + 2],
				alpha);

	if (s_font[fnt][c] != NULL)
		al_draw_tinted_bitmap(s_font[fnt][c], tint, x, y, 0);
}

/*--------------------------------------------------------------*/

static void
VideoA5_InitWSA(unsigned char *buf)
{
	const int WINDOW_W = 512;
	const int WINDOW_H = 512;

	void *wsa = WSA_LoadFile("STATIC.WSA", GFX_Screen_Get_ByIndex(SCREEN_2), GFX_Screen_GetSize_ByIndex(SCREEN_2), true);
	assert(wsa != NULL);

	const int num_frames = WSA_GetFrameCount(wsa);

	int x = 0, y = 0;

	VideoA5_SetBitmapFlags(ALLEGRO_MEMORY_BITMAP);

	ALLEGRO_BITMAP *wsacpy = al_create_bitmap(64, 64);

	VideoA5_SetBitmapFlags(ALLEGRO_VIDEO_BITMAP);

	al_set_target_bitmap(interface_texture);

	for (int frame = 0; frame < num_frames; frame++) {
		VideoA5_GetNextXY(WINDOW_W, WINDOW_H, x, y, 64, 64, 64, &x, &y);
		WSA_DisplayFrame(wsa, frame, 0, 0, SCREEN_0);

		VideoA5_CopyBitmap(SCREEN_WIDTH, buf, wsacpy, BLACK_COLOUR_0);
		al_draw_bitmap(wsacpy, 512 + x, y, 0);

		x += 64 + 1;
	}

	al_destroy_bitmap(wsacpy);
	WSA_Unload(wsa);
}

/* The large pictures of the structures and units, as the mentat shows them. */

enum {
	PREVIEW_MAX     = STRUCTURE_MAX + UNIT_MAX + 3,
	PREVIEW_WIDTH   = 184,
	PREVIEW_HEIGHT  = 112
};

static struct {
	const char *name;
	ALLEGRO_BITMAP *bmp;
	ALLEGRO_BITMAP *hires;      /* The same without its edge, in more detail, or NULL. */
} s_preview[PREVIEW_MAX];
static int s_preview_count;

/* The repainted film of a house: its crest beside its turning planet. */
static struct {
	char name[16];
	ALLEGRO_BITMAP *sky;
	ALLEGRO_BITMAP *crest;
	ALLEGRO_BITMAP *map;        /* The planet's surface: one and a half times around, pole to pole. */
} s_houseFilm;

static void
VideoA5_UninitPreviews(void)
{
	for (int i = 0; i < s_preview_count; i++) {
		al_destroy_bitmap(s_preview[i].bmp);
		al_destroy_bitmap(s_preview[i].hires);
	}

	s_preview_count = 0;

	al_destroy_bitmap(s_houseFilm.sky);
	al_destroy_bitmap(s_houseFilm.crest);
	al_destroy_bitmap(s_houseFilm.map);
	memset(&s_houseFilm, 0, sizeof(s_houseFilm));
}

/* gfx/hires/preview/<name>.jpg, for "ltank.wsa" ltank.jpg. */
static ALLEGRO_BITMAP *
VideoA5_LoadHiresPreview(const char *name)
{
	char base[16];
	char path[PATH_MAX];

	snprintf(base, sizeof(base), "%.*s", (int)strcspn(name, "."), name);

	for (char *c = base; *c != '\0'; c++)
		*c = tolower((unsigned char)*c);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(path, sizeof(path), "%s/gfx/hires/preview/%s.jpg", g_dune_data_dir, base);
#pragma GCC diagnostic pop

	if (!al_filename_exists(path))
		return NULL;

	al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
	return al_load_bitmap(path);
}

static void
VideoA5_LoadPreview(const char *name, unsigned char *buf)
{
	if (name == NULL || !File_Exists_Ex(SEARCHDIR_CAMPAIGN_DIR, name))
		return;

	for (int i = 0; i < s_preview_count; i++) {
		if (strcasecmp(s_preview[i].name, name) == 0)
			return;
	}

	void *wsa = WSA_LoadFile(name, GFX_Screen_Get_ByIndex(SCREEN_2), GFX_Screen_GetSize_ByIndex(SCREEN_2), false);
	if (wsa == NULL)
		return;

	if (WSA_DisplayFrame(wsa, 0, 0, 0, SCREEN_0)) {
		VideoA5_SetBitmapFlags(ALLEGRO_MEMORY_BITMAP);
		ALLEGRO_BITMAP *mem = al_create_bitmap(PREVIEW_WIDTH, PREVIEW_HEIGHT);
		VideoA5_CopyBitmap(SCREEN_WIDTH, buf, mem, BLACK_COLOUR_0);

		/* They are drawn at any size, so smoothly. */
		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR);
		ALLEGRO_BITMAP *bmp = al_clone_bitmap(mem);
		al_destroy_bitmap(mem);

		if (bmp != NULL) {
			s_preview[s_preview_count].name = name;
			s_preview[s_preview_count].bmp = bmp;
			s_preview[s_preview_count].hires = VideoA5_LoadHiresPreview(name);
			s_preview_count++;
		}
	}

	WSA_Unload(wsa);
}

static void
VideoA5_InitPreviews(unsigned char *buf)
{
	const int flags = al_get_new_bitmap_flags();

	VideoA5_UninitPreviews();

	for (int i = 0; i < STRUCTURE_MAX; i++)
		VideoA5_LoadPreview(g_table_structureInfo[i].o.wsa, buf);

	for (int i = 0; i < UNIT_MAX; i++)
		VideoA5_LoadPreview(g_table_unitInfo[i].o.wsa, buf);

	VideoA5_LoadPreview("fremen.wsa", buf);
	VideoA5_LoadPreview("worm.wsa", buf);
	VideoA5_LoadPreview("sardukar.wsa", buf);

	al_set_new_bitmap_flags(flags);
}

/* The part of a picture to keep when it does not fit: 0 is its left or top, 1 its right or bottom. */
static void
VideoA5_GetPreviewFocus(const char *name, float *fx, float *fy)
{
	static const struct {
		const char *name;
		float fx, fy;
	} focus[] = {
		{ "orni.wsa",     1.0f, 0.8f },
		{ "carryall.wsa", 0.8f, 0.2f },
		{ "infantry.wsa", 0.3f, 0.2f },
		{ "hyinfy.wsa",   0.5f, 0.1f },
		{ "fremen.wsa",   0.0f, 0.2f },
		{ "saboture.wsa", 0.4f, 0.1f },
		{ "gold-bb.wsa",  0.5f, 0.2f },
		{ "turret.wsa",   0.5f, 0.0f },
		{ "rturret.wsa",  0.5f, 0.0f },
		{ "palace.wsa",   0.4f, 0.3f },
		{ "headqrts.wsa", 0.4f, 0.3f },
		{ "wor.wsa",      0.5f, 0.6f },
	};

	*fx = 0.5f;
	*fy = 0.5f;

	for (unsigned int i = 0; i < lengthof(focus); i++) {
		if (strcasecmp(focus[i].name, name) == 0) {
			*fx = focus[i].fx;
			*fy = focus[i].fy;
			return;
		}
	}
}

/* The size of the pictures, without the black edge that some of them have. */
int
VideoA5_PreviewWidth(void)
{
	return PREVIEW_WIDTH - 4;
}

int
VideoA5_PreviewHeight(void)
{
	return PREVIEW_HEIGHT - 4;
}

/* Fill a rectangle with a picture, cutting off what does not fit.
 * @return False if there is no such picture.
 */
bool
VideoA5_DrawPreview(const char *name, float x, float y, float w, float h, float brightness)
{
	for (int i = 0; name != NULL && i < s_preview_count; i++) {
		if (strcasecmp(s_preview[i].name, name) != 0)
			continue;

		/* Without the black edge that some of them have. */
		const float maxw = PREVIEW_WIDTH - 4.0f;
		const float maxh = PREVIEW_HEIGHT - 4.0f;
		const float zoom = min(maxw / w, maxh / h);
		const float sw = zoom * w;
		const float sh = zoom * h;

		float fx, fy;
		VideoA5_GetPreviewFocus(name, &fx, &fy);

		const ALLEGRO_COLOR tint = al_map_rgb_f(brightness, brightness, brightness);
		ALLEGRO_BITMAP *hires = s_preview[i].hires;

		if (hires != NULL) {
			const float zx = al_get_bitmap_width(hires) / maxw;
			const float zy = al_get_bitmap_height(hires) / maxh;

			al_draw_tinted_scaled_bitmap(hires, tint,
					zx * fx * (maxw - sw), zy * fy * (maxh - sh), zx * sw, zy * sh, x, y, w, h, 0);
		} else {
			al_draw_tinted_scaled_bitmap(s_preview[i].bmp, tint,
					2.0f + fx * (maxw - sw), 2.0f + fy * (maxh - sh), sw, sh, x, y, w, h, 0);
		}

		return true;
	}

	return false;
}

/* gfx/hires/house/<name>_<part>, for "fartr.wsa" fartr_map.jpg. */
static ALLEGRO_BITMAP *
VideoA5_LoadHouseFilmPart(const char *name, const char *part)
{
	char base[16];
	char path[PATH_MAX];

	snprintf(base, sizeof(base), "%.*s", (int)strcspn(name, "."), name);
	for (char *c = base; *c != '\0'; c++)
		*c = tolower((unsigned char)*c);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(path, sizeof(path), "%s/gfx/hires/house/%s_%s", g_dune_data_dir, base, part);
#pragma GCC diagnostic pop

	return al_filename_exists(path) ? al_load_bitmap(path) : NULL;
}

/* A globe seen from the front, with a glow around it.  turn is 0 to 1. */
static void
VideoA5_DrawPlanet(ALLEGRO_BITMAP *map, float cx, float cy, float rx, float ry, float turn, ALLEGRO_COLOR glow)
{
	enum { COLS = 48, ROWS = 32, RING = 96 };
	static ALLEGRO_VERTEX v[(COLS + 1) * (ROWS + 1)];
	static int idx[COLS * ROWS * 6];
	ALLEGRO_VERTEX ring[2 * (RING + 1)];

	const float map_w = al_get_bitmap_width(map) / 1.5f;
	const float map_h = al_get_bitmap_height(map);
	int num = 0;

	for (int j = 0; j <= ROWS; j++) {
		const float lat = ALLEGRO_PI * (0.5f - (float)j / ROWS);

		for (int i = 0; i <= COLS; i++) {
			const float lon = ALLEGRO_PI * ((float)i / COLS - 0.5f);
			const float nx = sinf(lon) * cosf(lat);
			const float ny = -sinf(lat);
			const float nz = cosf(lon) * cosf(lat);

			/* The light comes from the upper left. */
			const float light = clamp(0.0f, 0.62f - 0.42f * nx - 0.32f * ny + 0.45f * nz, 1.0f);

			v[j * (COLS + 1) + i] = (ALLEGRO_VERTEX){
				.x = cx + rx * nx, .y = cy + ry * ny, .z = 0.0f,
				.u = map_w * (turn + 0.5f * i / COLS), .v = clamp(0.5f, map_h * j / ROWS, map_h - 0.5f),
				.color = al_map_rgb_f(light, light, light)
			};

			if (i < COLS && j < ROWS) {
				const int k = j * (COLS + 1) + i;
				const int quad[6] = { k, k + 1, k + COLS + 1, k + 1, k + COLS + 2, k + COLS + 1 };

				memcpy(&idx[num], quad, sizeof(quad));
				num += 6;
			}
		}
	}

	al_draw_indexed_prim(v, NULL, map, idx, num, ALLEGRO_PRIM_TRIANGLE_LIST);

	/* Inwards from the edge the glow is the thin air, outwards it fades into space. */
	const float radius[3] = { 0.86f, 1.0f, 1.09f };
	const float alpha[3] = { 0.0f, 0.75f, 0.0f };

	for (int band = 0; band < 2; band++) {
		for (int i = 0; i <= RING; i++) {
			const float a = 2.0f * ALLEGRO_PI * i / RING;

			for (int k = 0; k < 2; k++) {
				const float al = alpha[band + k];

				ring[2 * i + k] = (ALLEGRO_VERTEX){
					.x = cx + rx * radius[band + k] * cosf(a), .y = cy + ry * radius[band + k] * sinf(a), .z = 0.0f,
					.color = al_map_rgba_f(al * glow.r, al * glow.g, al * glow.b, al)
				};
			}
		}

		al_draw_prim(ring, NULL, NULL, 0, 2 * (RING + 1), ALLEGRO_PRIM_TRIANGLE_STRIP);
	}
}

/* The crest of a house beside its planet, laid out for the given rectangle.
 * @return False if it is not the film of a house, or if that has not been repainted.
 */
static bool
VideoA5_DrawHouseFilm(const char *name, float x, float y, float w, float h)
{
	static const struct {
		const char *name;
		unsigned char r, g, b;      /* The glow of the planet. */
	} houses[] = {
		{ "FARTR.WSA",  0x70, 0xB0, 0xFF },
		{ "FHARK.WSA",  0x90, 0x08, 0x04 },
		{ "FORDOS.WSA", 0x60, 0xB0, 0xFF },
		{ "FFREMN.WSA", 0xE0, 0x90, 0x40 },
		{ "FSARD.WSA",  0xB0, 0x70, 0xE0 },
		{ "FMERC.WSA",  0xD0, 0xC0, 0x50 },
	};
	const int turn_ticks = 12 * 60;

	unsigned int house = 0;
	while (house < lengthof(houses) && strcasecmp(houses[house].name, name) != 0)
		house++;

	if (house >= lengthof(houses))
		return false;

	if (strcasecmp(s_houseFilm.name, name) != 0) {
		const int flags = al_get_new_bitmap_flags();

		al_destroy_bitmap(s_houseFilm.sky);
		al_destroy_bitmap(s_houseFilm.crest);
		al_destroy_bitmap(s_houseFilm.map);

		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
		snprintf(s_houseFilm.name, sizeof(s_houseFilm.name), "%s", name);
		s_houseFilm.sky = VideoA5_LoadHouseFilmPart(name, "sky.jpg");
		s_houseFilm.crest = VideoA5_LoadHouseFilmPart(name, "crest.png");
		s_houseFilm.map = VideoA5_LoadHouseFilmPart(name, "map.jpg");
		al_set_new_bitmap_flags(flags);
	}

	if (s_houseFilm.sky == NULL || s_houseFilm.crest == NULL || s_houseFilm.map == NULL)
		return false;

	/* Pixels of the 320x200 screen are a fifth higher than wide. */
	const float sky_w = al_get_bitmap_width(s_houseFilm.sky);
	const float sky_h = al_get_bitmap_height(s_houseFilm.sky);
	const float zoom = min(sky_w / w, sky_h / (1.2f * h));
	const float sw = zoom * w;
	const float sh = zoom * 1.2f * h;
	al_draw_scaled_bitmap(s_houseFilm.sky, (sky_w - sw) / 2, (sky_h - sh) / 2, sw, sh, x, y, w, h, 0);

	/* The crests are cut from the picture of the house selection, at 8 pixels for one. */
	const float scale = min(w / PREVIEW_WIDTH, 1.2f * h / PREVIEW_HEIGHT);
	const float crest_w = scale * al_get_bitmap_width(s_houseFilm.crest) / 8.0f;
	const float crest_h = scale * al_get_bitmap_height(s_houseFilm.crest) / 8.0f;
	const float cy = y + 0.53f * h;
	al_draw_scaled_bitmap(s_houseFilm.crest, 0, 0, al_get_bitmap_width(s_houseFilm.crest), al_get_bitmap_height(s_houseFilm.crest),
			x + 0.26f * w - crest_w / 2, cy - crest_h / 2, crest_w, crest_h, 0);

	const float rx = 37.0f * scale;
	const float turn = (float)(Timer_GetTicks() % turn_ticks) / turn_ticks;
	VideoA5_DrawPlanet(s_houseFilm.map, x + 0.74f * w, cy, rx, rx / 1.2f, turn,
			al_map_rgb(houses[house].r, houses[house].g, houses[house].b));

	return true;
}

/* Whether there is a more detailed picture in gfx/hires for a CPS file. */
bool
VideoA5_HasHiresPicture(const char *filename)
{
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "%s/gfx/hires/%s.png", g_dune_data_dir, filename);
	return al_filename_exists(path);
}

/* Whether a house has a repainted film. */
bool
VideoA5_HasHouseFilm(const char *name)
{
	ALLEGRO_BITMAP *crest = VideoA5_LoadHouseFilmPart(name, "crest.png");
	const bool found = (crest != NULL);

	al_destroy_bitmap(crest);
	return found;
}

static ALLEGRO_BITMAP *
VideoA5_GetHouseShield(enum HouseType houseID)
{
	static ALLEGRO_BITMAP *s_shield[HOUSE_NEUTRAL];
	static bool s_loaded[HOUSE_NEUTRAL];

	if (!s_loaded[houseID]) {
		const int flags = al_get_new_bitmap_flags();

		s_loaded[houseID] = true;
		al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP | ALLEGRO_MIN_LINEAR | ALLEGRO_MAG_LINEAR | ALLEGRO_MIPMAP);
		s_shield[houseID] = VideoA5_LoadHouseFilmPart(House_GetWSAHouseFilename(houseID), "shield.png");
		al_set_new_bitmap_flags(flags);
	}

	return s_shield[houseID];
}

bool
VideoA5_HasHouseShield(enum HouseType houseID)
{
	return VideoA5_GetHouseShield(houseID) != NULL;
}

/* The shield of a house on the screen of the house selection: 96 by 100 in Dune II's picture. */
void
VideoA5_DrawHouseShield(enum HouseType houseID, float x, float y, float w, float h)
{
	ALLEGRO_BITMAP *shield = VideoA5_GetHouseShield(houseID);

	if (shield != NULL)
		al_draw_scaled_bitmap(shield, 0, 0, al_get_bitmap_width(shield), al_get_bitmap_height(shield), x, y, w, h, 0);
}

/* Whether this is the repainted film of a house that was drawn last. */
bool
VideoA5_IsHouseFilm(const char *name)
{
	return s_houseFilm.map != NULL && strcasecmp(s_houseFilm.name, name) == 0;
}

/* The same, but only if the picture has been repainted. */
bool
VideoA5_DrawHiresPreview(const char *name, float x, float y, float w, float h)
{
	if (VideoA5_DrawHouseFilm(name, x, y, w, h))
		return true;

	for (int i = 0; i < s_preview_count; i++) {
		if (strcasecmp(s_preview[i].name, name) == 0)
			return (s_preview[i].hires != NULL) && VideoA5_DrawPreview(name, x, y, w, h, 1.0f);
	}

	return false;
}

/* The picture that belongs to one of the small icons, or else that icon. */
void
VideoA5_DrawShapePreview(enum ShapeID shapeID, float x, float y, float w, float h)
{
	const char *name = NULL;

	switch (shapeID) {
		case SHAPE_FREMEN:
		case SHAPE_FREMEN_SQUAD:
			name = "fremen.wsa";
			break;

		case SHAPE_SARDAUKAR:
			name = g_table_unitInfo[UNIT_TROOPERS].o.wsa;
			break;

		case SHAPE_DEATH_HAND:
			name = g_table_unitInfo[UNIT_MISSILE_HOUSE].o.wsa;
			break;

		case SHAPE_SANDWORM:
			name = "worm.wsa";
			break;

		default:
			for (int i = 0; i < STRUCTURE_MAX && name == NULL; i++) {
				if (g_table_structureInfo[i].o.spriteID == shapeID)
					name = g_table_structureInfo[i].o.wsa;
			}

			for (int i = 0; i < UNIT_MAX && name == NULL; i++) {
				if (g_table_unitInfo[i].o.spriteID == shapeID)
					name = g_table_unitInfo[i].o.wsa;
			}
			break;
	}

	if (!VideoA5_DrawPreview(name, x, y, w, h, 1.0f)) {
		/* The icons are 32x24: keep that shape. */
		const float iw = min(w, h * 32.0f / 24.0f);

		Prim_FillRect_RGBA(x, y, x + w, y + h, 0x20, 0x20, 0x18, 0xFF);
		Shape_DrawScale(shapeID, x + (w - iw) / 2, y, iw, h, 0, 0);
	}
}

/* A part of the menu bar that stands out from it, with a soft shadow on the marble. */
void
VideoA5_DrawMenuBarPart(enum CPSID cpsID, int left, int top, int w, int h, int x, int y)
{
	const struct CPSSpecialCoord *coord = &cps_special_coord[cpsID];

	for (int i = 3; i > 0; i--)
		al_draw_filled_rectangle(x + 0.5f, y + 0.5f, x + w + 0.45f * i, y + h + 0.4f * i, al_map_rgba(0, 0, 0, 34));

	al_draw_bitmap_region(interface_texture, coord->tx + left, coord->ty + top, w, h, x, y, 0);
}

/* A box like the one of the credits, for fewer digits. */
void
VideoA5_DrawCreditsBox(int x, int cells)
{
	const struct CPSSpecialCoord *coord = &cps_special_coord[CPS_MENUBAR_RIGHT];
	const int sx = coord->tx + 256 - coord->cx;
	const int w = 3 + 10 * cells;

	al_draw_bitmap_region(interface_texture, sx, coord->ty + 1, w, 15, x, 1, 0);
	al_draw_bitmap_region(interface_texture, coord->tx + coord->w - 2, coord->ty + 1, 2, 15, x + w - 1, 1, 0);
}

/* Until VideoA5_EndScaled, (0, 0) is at (x, y) and everything is drawn at another scale. */
static ALLEGRO_TRANSFORM s_unscaled;

void
VideoA5_BeginScaled(float x, float y, float scale)
{
	ALLEGRO_TRANSFORM trans;

	al_copy_transform(&s_unscaled, al_get_current_transform());
	al_build_transform(&trans, x, y, scale, scale, 0.0f);
	al_compose_transform(&trans, &s_unscaled);
	al_use_transform(&trans);
}

void
VideoA5_EndScaled(void)
{
	al_use_transform(&s_unscaled);
}

bool
VideoA5_DrawWSA(void *wsa, int frame, int sx, int sy, int dx, int dy, int w, int h)
{
	VideoA5_ResizeScratchBitmap(w, h);
	if (scratch == NULL)
		return false;

	if (wsa != NULL) {
		if (!WSA_DisplayFrame(wsa, frame, 0, 0, SCREEN_0))
			return false;
	}

	const unsigned char *buf = GFX_Screen_Get_ByIndex(SCREEN_0);

	VideoA5_CopyBitmap(SCREEN_WIDTH, &buf[SCREEN_WIDTH * sy + sx], scratch, BLACK_COLOUR_0);
	al_draw_bitmap(scratch, dx, dy, 0);

	return true;
}

/* Fill a dw x dh rectangle with a w x h film, cutting off what does not fit.  The white line
 * that many films have around them is left out, unless the size is the same.
 */
bool
VideoA5_DrawWSAWide(void *wsa, int frame, int w, int h, int dx, int dy, int dw, int dh)
{
	if (dw == w && dh == h)
		return VideoA5_DrawWSA(wsa, frame, 0, 0, dx, dy, w, h);

	VideoA5_ResizeScratchBitmap(w, h);
	if (scratch == NULL)
		return false;

	if (!WSA_DisplayFrame(wsa, frame, 0, 0, SCREEN_0))
		return false;

	const float border = 2.0f;
	const float zoom = min((w - 2 * border) / dw, (h - 2 * border) / dh);
	const float cols = zoom * dw;
	const float rows = zoom * dh;

	VideoA5_CopyBitmap(SCREEN_WIDTH, GFX_Screen_Get_ByIndex(SCREEN_0), scratch, BLACK_COLOUR_0);
	al_draw_scaled_bitmap(scratch, (w - cols) / 2, (h - rows) / 2, cols, rows, dx, dy, dw, dh, 0);

	return true;
}

void
VideoA5_DrawWSAStatic(int frame, int x, int y)
{
	const int WINDOW_W = 512;
	const int WINDOW_H = 512;
	const int tx = frame % (WINDOW_W / 65);
	const int ty = frame / (WINDOW_H / 65);
	const int sx = 512 + 65 * tx;
	const int sy = 65 * ty;
	assert(0 <= frame && frame < 21);

	al_draw_bitmap_region(interface_texture, sx, sy, 64, 64, x, y, 0);
}

/*--------------------------------------------------------------*/

static int
VideoA5_GetMinimapColour(enum HouseType houseID)
{
	if (houseID == g_playerHouseID && g_gameConfig.houseColorPalette < HOUSE_NEUTRAL)
		return g_table_houseInfo[g_gameConfig.houseColorPalette].minimapColor;

	return g_table_houseInfo[houseID].minimapColor;
}

void
Video_DrawMinimap(int left, int top, int map_scale, enum MinimapDrawMode mode)
{
	const MapInfo *mapInfo = &g_mapInfos[map_scale];
	bool redraw = false;
	int sandworm_position[4 * 2];
	int num_sandworms = 0;

	if (mode == MINIMAP_RESTORE) {
		al_draw_scaled_bitmap(s_minimap, 0.0f, 0.0f, mapInfo->sizeX, mapInfo->sizeY,
				left, top, (map_scale + 1.0f) * mapInfo->sizeX, (map_scale + 1.0f) * mapInfo->sizeY, 0);
		return;
	}

	for (int y = 0; y < mapInfo->sizeY; y++) {
		uint16 packed = Tile_PackXY(mapInfo->minX, mapInfo->minY + y);
		int i = mapInfo->sizeX * y;

		for (int x = 0; x < mapInfo->sizeX; x++, i++, packed++) {
			const Tile *t = &g_map[packed];
			int colour = 12;

			if (mode == 1) {
				uint16 type = Map_GetLandscapeTypeOriginal(packed);
				colour = g_table_landscapeInfo[type].radarColour;
			} else if (g_playerHouse->flags.radarActivated
					&& Map_IsUnveiledToHouse(g_playerHouseID, packed)) {
				Unit *u;

				if (enhancement_fog_of_war && g_mapVisible[packed].timeout[g_playerHouseID] <= g_timerGame) {
				} else if (t->hasUnit && ((u = Unit_Get_ByPackedTile(packed)) != NULL)) {
					if (u->o.type == UNIT_SANDWORM) {
						/* Really shouldn't have more than 3, but anyway. */
						if (num_sandworms < 6) {
							sandworm_position[2*num_sandworms + 0] = x;
							sandworm_position[2*num_sandworms + 1] = y;
							num_sandworms++;
						}
					} else {
						colour = VideoA5_GetMinimapColour(Unit_GetHouseID(u));
					}
				}

				if (colour == 12) {
					uint16 type = Map_GetLandscapeTypeVisible(packed);

					if (g_table_landscapeInfo[type].radarColour == 0xFFFF) {
						colour = VideoA5_GetMinimapColour(t->houseID);
					} else if (enhancement_fog_of_war && g_mapVisible[packed].timeout[g_playerHouseID] <= g_timerGame) {
						colour = -g_table_landscapeInfo[type].radarColour;
					} else {
						colour = g_table_landscapeInfo[type].radarColour;
					}
				}
			} else if (t->hasStructure && t->houseID == g_playerHouseID) {
				colour = VideoA5_GetMinimapColour(t->houseID);
			}

			if (s_minimap_colour[i] != colour) {
				s_minimap_colour[i] = colour;
				redraw = true;
			}
		}
	}

	if (redraw) {
		ALLEGRO_LOCKED_REGION *reg = al_lock_bitmap(s_minimap, ALLEGRO_PIXEL_FORMAT_ABGR_8888_LE, ALLEGRO_LOCK_WRITEONLY);

		for (int y = 0; y < mapInfo->sizeY; y++) {
			unsigned char *row = &((unsigned char *)reg->data)[reg->pitch*y];

			for (int x = 0; x < mapInfo->sizeX; x++) {
				if (s_minimap_colour[mapInfo->sizeX * y + x] >= 0) {
					const unsigned char c = s_minimap_colour[mapInfo->sizeX * y + x];

					row[reg->pixel_size*x + 0] = paletteRGB[3*c + 0];
					row[reg->pixel_size*x + 1] = paletteRGB[3*c + 1];
					row[reg->pixel_size*x + 2] = paletteRGB[3*c + 2];
					row[reg->pixel_size*x + 3] = 0xFF;
				} else {
					const unsigned char c = -s_minimap_colour[mapInfo->sizeX * y + x];

					/* Negative colour denotes darkened for fog of war. */
					row[reg->pixel_size*x + 0] = paletteRGB[3*c + 0] / 2;
					row[reg->pixel_size*x + 1] = paletteRGB[3*c + 1] / 2;
					row[reg->pixel_size*x + 2] = paletteRGB[3*c + 2] / 2;
					row[reg->pixel_size*x + 3] = 0xFF;
				}
			}
		}

		al_unlock_bitmap(s_minimap);
	}

	al_draw_scaled_bitmap(s_minimap, 0.0f, 0.0f, mapInfo->sizeX, mapInfo->sizeY,
			left, top, (map_scale + 1.0f) * mapInfo->sizeX, (map_scale + 1.0f) * mapInfo->sizeY, 0);

	/* Always redraw sandworms because they glow. */
	for (int i = 0; i < num_sandworms; i++) {
		const float x1 = left + (map_scale + 1.0f) * (sandworm_position[2*i + 0] + 0) + 0.01f;
		const float y1 = top  + (map_scale + 1.0f) * (sandworm_position[2*i + 1] + 0) + 0.01f;
		const float x2 = left + (map_scale + 1.0f) * (sandworm_position[2*i + 0] + 1) - 0.01f;
		const float y2 = top  + (map_scale + 1.0f) * (sandworm_position[2*i + 1] + 1) - 0.01f;

		al_draw_filled_rectangle(x1, y1, x2, y2, paltoRGB[0xFF]);
	}
}

/*--------------------------------------------------------------*/

int
VideoA5_GetDesktopWidth(void)
{
  ALLEGRO_MONITOR_INFO info;
  al_get_monitor_info(0, &info);

  return info.x2 - info.x1;
}

int
VideoA5_GetDesktopHeight(void)
{
  ALLEGRO_MONITOR_INFO info;
  al_get_monitor_info(0, &info);

  return info.y2 - info.y1;
}

/*--------------------------------------------------------------*/

static void
VideoA5_InitCursor(unsigned char *buf)
{
	/* Double-sized mouse cursors on 640x400 and above.
	 * Note that Windows cursors are always 32x32, so we can't go
	 * above 2x scaling.  Also, we can't do the shifting trick/hack.
	 */
	const int sw = 16;
	const int sh = 16;
	
	const int monitor_width = VideoA5_GetDesktopWidth();

#ifdef ALLEGRO_WINDOWS
	const int scale = 2;
	const int dw = scale * sw;
	const int dh = scale * sh;
#else
	const int scale = max(1, (monitor_width / 640) - 1);
	const int dw = scale * (sw + 8);
	const int dh = scale * (sh + 8);
#endif

	VideoA5_SetBitmapFlags(ALLEGRO_MEMORY_BITMAP);

	ALLEGRO_BITMAP *bmp = al_create_bitmap(dw, dh);
	assert(bmp != NULL);

	VideoA5_SetBitmapFlags(ALLEGRO_VIDEO_BITMAP);

	al_set_target_bitmap(bmp);

	for (int i = 0; i < CURSOR_MAX; i++) {
		ALLEGRO_BITMAP *src = s_shape[i][HOUSE_HARKONNEN];

		memset(buf, 0, SCREEN_WIDTH * sh);
		al_clear_to_color(al_map_rgba(0x00, 0x00, 0x00, 0x00));

		GUI_DrawSprite_(SCREEN_0, g_sprites[i], 0, 0, 0, 0);
		VideoA5_CopyBitmap(SCREEN_WIDTH, buf, src, TRANSPARENT_COLOUR_0);

#ifdef ALLEGRO_WINDOWS
		al_draw_scaled_bitmap(src, 0.0f, 0.0f, sw, sh, 0.0f, 0.0f, dw, dh, 0);

		s_cursor[i] = al_create_mouse_cursor(bmp, scale * cursor_focus[i].x, scale * cursor_focus[i].y);
#else
		al_draw_scaled_bitmap(src, 0.0f, 0.0f, sw, sh,
				scale * (8 - cursor_focus[i].x), scale * (8 - cursor_focus[i].y), scale * sw, scale * sh, 0);

		s_cursor[i] = al_create_mouse_cursor(bmp, scale * 8, scale * 8);
#endif
	}

	al_set_mouse_cursor(display, s_cursor[0]);
	al_destroy_bitmap(bmp);
	Mouse_SwitchHWCursor();
}

void
Video_InitMentatSprites(bool use_benepal)
{
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int TEXTURE_W = 256;
	const int TEXTURE_H = 256;
	const enum WindowID old_widget = Widget_SetCurrentWidget(WINDOWID_RENDER_TEXTURE);
	const uint16 old_screen = GFX_Screen_SetActive(0);
	ALLEGRO_BITMAP *old_target = al_get_target_bitmap();

	unsigned char *buf = GFX_Screen_GetActive();
	memset(buf, 0, WINDOW_W * TEXTURE_H);

	al_destroy_bitmap(mentat_texture);
	mentat_texture = al_create_bitmap(TEXTURE_W, TEXTURE_H);
	assert(mentat_texture != NULL);

	al_set_target_bitmap(mentat_texture);

	if (use_benepal)
		VideoA5_ReadPalette("BENE.PAL");

	GUI_Palette_CreateRemap(HOUSE_HARKONNEN);

	int x = 1;
	int y = 1;
	int row_h = 0;

	for (int i = 0; i < 15; i++) {
		const enum ShapeID shapeID = SHAPE_MENTAT_EYES + i;
		al_destroy_bitmap(s_shape[shapeID][HOUSE_HARKONNEN]);

		s_shape[shapeID][HOUSE_HARKONNEN] = VideoA5_ExportShape(shapeID, x, y, row_h, &x, &y, &row_h, g_remap);
	}

	VideoA5_CopyBitmap(WINDOW_W, buf, mentat_texture, TRANSPARENT_COLOUR_0);
	VideoA5_ReadPalette("IBM.PAL");

#if OUTPUT_TEXTURES
	al_save_bitmap("mentat.png", mentat_texture);
#endif

	GFX_Screen_SetActive(old_screen);
	al_set_target_bitmap(old_target);
	Widget_SetCurrentWidget(old_widget);
}

/* The shapes of the buildings, for their shadows, from their pictures in Atreides blue. */
static void
VideoA5_InitRelief(unsigned char *buf)
{
	static const struct { enum IconMapEntries group; int w, h; } buildings[] = {
		{ ICM_ICONGROUP_HOUSE_PALACE, 3, 3 },          { ICM_ICONGROUP_LIGHT_VEHICLE_FACTORY, 2, 2 },
		{ ICM_ICONGROUP_HEAVY_VEHICLE_FACTORY, 3, 2 }, { ICM_ICONGROUP_HI_TECH_FACTORY, 3, 2 },
		{ ICM_ICONGROUP_IX_RESEARCH, 2, 2 },           { ICM_ICONGROUP_WOR_TROOPER_FACILITY, 2, 2 },
		{ ICM_ICONGROUP_CONSTRUCTION_YARD, 2, 2 },     { ICM_ICONGROUP_INFANTRY_BARRACKS, 2, 2 },
		{ ICM_ICONGROUP_WINDTRAP_POWER, 2, 2 },        { ICM_ICONGROUP_STARPORT_FACILITY, 3, 3 },
		{ ICM_ICONGROUP_SPICE_REFINERY, 3, 2 },        { ICM_ICONGROUP_VEHICLE_REPAIR_CENTRE, 3, 2 },
		{ ICM_ICONGROUP_BASE_DEFENSE_TURRET, 1, 1 },   { ICM_ICONGROUP_BASE_ROCKET_TURRET, 1, 1 },
		{ ICM_ICONGROUP_SPICE_STORAGE_SILO, 2, 2 },    { ICM_ICONGROUP_RADAR_OUTPOST, 2, 2 },
	};
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const uint16 ground[2] = {
		g_iconMap[g_iconMap[ICM_ICONGROUP_CONCRETE_SLAB] + 2],
		g_landscapeSpriteID + 16   /* Gravel. */
	};

	Relief_InitBegin(paletteRGB);

	for (int i = 0; i < 2; i++) {
		memset(buf, 0, WINDOW_W * TILE_SIZE);
		GFX_DrawSprite_(ground[i], 0, 0, HOUSE_ATREIDES);
		Relief_InitGround(buf, WINDOW_W, TILE_SIZE, TILE_SIZE);
		Relief_InitFlat(ground[i]);
	}

	const int landscape = VideoA5_NumIconsInGroup(ICM_ICONGROUP_LANDSCAPE);
	for (int i = 0; i < landscape; i++)
		Relief_InitFlat(g_iconMap[g_iconMap[ICM_ICONGROUP_LANDSCAPE] + i]);

	for (unsigned int i = 0; i < lengthof(buildings); i++) {
		const int w = buildings[i].w, h = buildings[i].h;
		const uint16 *iconIDs = &g_iconMap[g_iconMap[buildings[i].group]];
		const int states = VideoA5_NumIconsInGroup(buildings[i].group) / (w * h);

		/* First as it is when finished, then being built and in ruins. */
		for (int s = 0; s < states; s++) {
			const uint16 *ids = &iconIDs[((s + 2) % states) * w * h];

			memset(buf, 0, WINDOW_W * h * TILE_SIZE);
			for (int t = 0; t < w * h; t++)
				GFX_DrawSprite_(ids[t], t % w * TILE_SIZE, t / w * TILE_SIZE, HOUSE_ATREIDES);

			for (unsigned int k = 0; k < lengthof(s_pads); k++) {
				for (int y = s_pads[k].y; s_pads[k].group == buildings[i].group && y < s_pads[k].y + s_pads[k].h; y++)
					memset(buf + WINDOW_W * y + s_pads[k].x, 0, s_pads[k].w);
			}

			Relief_InitBuilding(ids, w, h, buf, WINDOW_W);
		}
	}

	Relief_InitEnd();
}

void
VideoA5_InitSprites(void)
{
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int WINDOW_H = g_widgetProperties[WINDOWID_RENDER_TEXTURE].height;
	const Screen oldScreenID = GFX_Screen_SetActive(SCREEN_0);
	const enum WindowID old_widget = Widget_SetCurrentWidget(WINDOWID_RENDER_TEXTURE);

	unsigned char *buf = GFX_Screen_GetActive();

	VideoA5_ReadPalette("IBM.PAL");

	memset(buf, 0, WINDOW_W * WINDOW_H);
	VideoA5_InitIcons(buf);

	memset(buf, 0, WINDOW_W * WINDOW_H);
	VideoA5_InitShapes(buf);
	VideoA5_InitCursor(buf);

	VideoA5_InitRelief(buf);

	memset(buf, 0, WINDOW_W * WINDOW_H);
	VideoA5_InitCPS();
	memset(buf, 0, WINDOW_W * WINDOW_H);
	VideoA5_InitWSA(buf);
	memset(buf, 0, WINDOW_W * WINDOW_H);
	VideoA5_InitPreviews(buf);
	al_set_target_bitmap(interface_texture);
	memset(buf, 0, WINDOW_W * WINDOW_H);
	VideoA5_InitFonts(buf);

#if OUTPUT_TEXTURES
	al_save_bitmap("interface.png", interface_texture);
#endif

	const int bitmap_flags = al_get_new_bitmap_flags();
	al_set_new_bitmap_flags(bitmap_flags & ~ALLEGRO_NO_PRESERVE_TEXTURE);
	interface_texture = VideoA5_ConvertToVideoBitmap(interface_texture);
	al_set_new_bitmap_flags(bitmap_flags);
	VideoA5_InitFonts(NULL);

	al_set_target_backbuffer(display);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ALPHA, ALLEGRO_INVERSE_ALPHA);

	GFX_Screen_SetActive(oldScreenID);
	Widget_SetCurrentWidget(old_widget);
}

void
VideoA5_DisplayFound(void)
{
	VideoA5_UninitCPSStore();

	al_destroy_bitmap(scratch);
	scratch = NULL;

	memset(s_minimap_colour, 0, sizeof(s_minimap_colour));
}

int
VideoA5_GetHeight(enum ShapeID shapeID)
{
	if (shapeID == SHAPE_INVALID)
		return 0;

	return al_get_bitmap_height(s_shape[shapeID][HOUSE_HARKONNEN]);
}

int VideoA5_GetWidth(enum ShapeID shapeID)
{
	if (shapeID == SHAPE_INVALID)
		return 0;

	return al_get_bitmap_width(s_shape[shapeID][HOUSE_HARKONNEN]);
}

struct DisplayMode* VideoA5_GetDisplayModes(void)
{
	int num_modes = VideoA5_GetNumDisplayModes();
	struct DisplayMode* displayModes = (DisplayMode*)calloc(num_modes, sizeof(struct DisplayMode));
	for (int i = 0; i < num_modes; ++i)
	{
		ALLEGRO_DISPLAY_MODE admode;
		if (al_get_display_mode(i, &admode) == &admode)
		{

			// check if we already have this resolution in displayModes, 
			// since allegro returns resolutions multiple times (per refresh rate).
			bool alreadyPresent = false;
			for (int j = 0; j < num_modes; ++j)
			{
				if (displayModes[j].width == admode.width && displayModes[j].height == admode.height)
				{
					alreadyPresent = true;
					break;
				}
			}
			if(!alreadyPresent) {
				displayModes[i].width = admode.width;
				displayModes[i].height = admode.height;
			}
		}
	}

	return displayModes;
}

int VideoA5_GetNumDisplayModes(void)
{
	return al_get_num_display_modes();
}

int VideoA5_GetCurrentDisplayMode(void)
{
	struct DisplayMode* resolutions = VideoA5_GetDisplayModes();
	int numDisplayModes = VideoA5_GetNumDisplayModes();
	
	for (int i=0; i < numDisplayModes; ++i) {
		if (resolutions[i].width != 0 && resolutions[i].width == g_gameConfig.displayMode.width && resolutions[i].height == g_gameConfig.displayMode.height) {
			return i;
		}
	}
	return 0;
}

/* Redraw the house coloured sidebar of houseID in the interface texture. */
static void
VideoA5_RedrawHouseSidebar(enum HouseType houseID, uint8 colourHouse)
{
	unsigned char *buf = GFX_Screen_Get_ByIndex(SCREEN_1);

	VideoA5_SetBitmapFlags(ALLEGRO_MEMORY_BITMAP);
	ALLEGRO_BITMAP *bmp = al_create_bitmap(SCREEN_WIDTH, SCREEN_HEIGHT);
	VideoA5_SetBitmapFlags(ALLEGRO_VIDEO_BITMAP);

	if (bmp == NULL)
		return;

	Sprites_LoadImage(SEARCHDIR_GLOBAL_DATA_DIR, "SCREEN.CPS", SCREEN_1, NULL);
	GUI_Palette_CreateRemapColour(colourHouse);
	GUI_Palette_RemapScreen(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, SCREEN_1, g_remap);
	VideoA5_CopyBitmap(SCREEN_WIDTH, buf, bmp, TRANSPARENT_COLOUR_0);

	al_set_target_bitmap(interface_texture);
	al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);

	const struct CPSSpecialCoord *coord;

	coord = &cps_special_coord[CPS_SIDEBAR_TOP];
	VideoA5_DrawBitmapRegion_Padded(bmp, coord, coord->tx + 17 * houseID, coord->ty + 4 * houseID, true, false);

	coord = &cps_special_coord[CPS_SIDEBAR_MIDDLE];
	VideoA5_DrawBitmapRegion_Padded(bmp, coord, coord->tx + 17 * houseID, coord->ty + 4 * houseID, true, true);

	coord = &cps_special_coord[CPS_SIDEBAR_BOTTOM];
	VideoA5_DrawBitmapRegion_Padded(bmp, coord, coord->tx + 17 * houseID, coord->ty + 23 * houseID, true, true);

	al_destroy_bitmap(bmp);
}

/* Redraw the pre-rendered shapes and icons of houseID in place.  The
 * player's house uses the house colour option, other houses their own.
 */
static void
VideoA5_RedrawHouseSprites(enum HouseType houseID, unsigned char *buf)
{
	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const uint8 colourHouse = (houseID == g_playerHouseID && g_gameConfig.houseColorPalette < HOUSE_NEUTRAL)
		? g_gameConfig.houseColorPalette
		: houseID;

	GUI_Palette_CreateRemapColour(colourHouse);

	for (int group = 0; shape_data[group].start != -1; group++) {
		if (shape_data[group].start == -2 || !shape_data[group].remap)
			continue;

		/* Deviator gas has its own remap, which does not depend on the colour option. */
		if (shape_data[group].start == SHAPE_DEVIATOR_GAS_CLOUD)
			continue;

		for (int shapeID = shape_data[group].start; shapeID <= shape_data[group].end; shapeID++) {
			ALLEGRO_BITMAP *bmp = s_shape[shapeID][houseID];
			if (bmp == NULL)
				continue;

			memset(buf, 0, WINDOW_W * al_get_bitmap_height(bmp));

			if (shapeID == SHAPE_RADIO_BUTTON_OFF || shapeID == SHAPE_RADIO_BUTTON_ON) {
				const uint8 backup = g_remap[RADIO_BUTTON_BACKGROUND_COLOUR];
				g_remap[RADIO_BUTTON_BACKGROUND_COLOUR] = 0;
				GUI_DrawSprite_(SCREEN_0, g_sprites[shapeID], 0, 0, WINDOWID_RENDER_TEXTURE, 0x100, g_remap, 1);
				g_remap[RADIO_BUTTON_BACKGROUND_COLOUR] = backup;
			} else {
				GUI_DrawSprite_(SCREEN_0, g_sprites[shapeID], 0, 0, WINDOWID_RENDER_TEXTURE, 0x100, g_remap, 1);
			}

			VideoA5_CopyBitmap(WINDOW_W, buf, bmp, TRANSPARENT_COLOUR_0);
		}
	}

	for (int i = 0; icon_data[i].group < ICM_ICONGROUP_EOF; i++) {
		const int num = VideoA5_NumIconsInGroup(icon_data[i].group);
		const int num_common = (icon_data[i].num_common < 0) ? num : icon_data[i].num_common;

		for (int idx = num_common; idx < num; idx++) {
			const uint16 iconID = g_iconMap[g_iconMap[icon_data[i].group] + idx];
			const IconCoord *coord = &s_icon[iconID][houseID];

			if (coord->sx == 0 && coord->sy == 0)
				continue;

			memset(buf, 0, WINDOW_W * TILE_SIZE);
			GFX_DrawSprite_(iconID, 0, 0, colourHouse);

			ALLEGRO_BITMAP *tile = al_create_sub_bitmap(icon_texture, coord->sx, coord->sy, TILE_SIZE, TILE_SIZE);
			if (tile == NULL)
				continue;

			VideoA5_CopyBitmap(WINDOW_W, buf, tile, TRANSPARENT_COLOUR_0);
			al_destroy_bitmap(tile);
		}
	}

	VideoA5_RedrawHouseSidebar(houseID, colourHouse);
}

void
VideoA5_GetHouseRamp(enum HouseType houseID, unsigned char ramp[7][3])
{
	/* As VideoA5_RedrawHouseSprites. */
	const uint8 colourHouse = (houseID == g_playerHouseID && g_gameConfig.houseColorPalette < HOUSE_NEUTRAL)
		? g_gameConfig.houseColorPalette
		: houseID;

	memcpy(ramp, &paletteRGB[3 * (0x90 + 16 * colourHouse)], 7 * 3);
}

/* Redraw the sprites that depend on the player's house colour, after
 * the house colour option or the player's house has changed.
 */
void
VideoA5_RebuildPlayerHouse(void)
{
	static enum HouseType s_prevPlayerHouseID = HOUSE_INVALID;

	Video_RefreshHouseColours();
	HDModels_RefreshHouses();

	if (shape_texture == NULL || icon_texture == NULL)
		return;

	const int WINDOW_W = g_widgetProperties[WINDOWID_RENDER_TEXTURE].width;
	const int WINDOW_H = g_widgetProperties[WINDOWID_RENDER_TEXTURE].height;
	const Screen oldScreenID = GFX_Screen_SetActive(SCREEN_0);
	const enum WindowID old_widget = Widget_SetCurrentWidget(WINDOWID_RENDER_TEXTURE);
	unsigned char *buf = GFX_Screen_GetActive();

	ALLEGRO_STATE state;
	al_store_state(&state, ALLEGRO_STATE_TARGET_BITMAP | ALLEGRO_STATE_BLENDER);

	/* The sprites are drawn through SCREEN_0, so preserve its contents. */
	unsigned char *backup = malloc(WINDOW_W * WINDOW_H);
	unsigned char *backup1 = malloc(SCREEN_WIDTH * SCREEN_HEIGHT);
	if (backup != NULL && backup1 != NULL) {
		memcpy(backup, buf, WINDOW_W * WINDOW_H);
		memcpy(backup1, GFX_Screen_Get_ByIndex(SCREEN_1), SCREEN_WIDTH * SCREEN_HEIGHT);

		/* Return the previous player's house to its own colours. */
		if (s_prevPlayerHouseID < HOUSE_NEUTRAL && s_prevPlayerHouseID != g_playerHouseID)
			VideoA5_RedrawHouseSprites(s_prevPlayerHouseID, buf);

		if (g_playerHouseID < HOUSE_NEUTRAL)
			VideoA5_RedrawHouseSprites(g_playerHouseID, buf);

		s_prevPlayerHouseID = g_playerHouseID;

		/* Icon padding is copied from the edges of neighbouring icons. */
		IconConnectivity *connect = VideoA5_CreateIconConnectivities();

		/* The buildings without a floor are made from the icons, so make them again. */
		if (icon_texture_open != NULL) {
			al_set_target_bitmap(icon_texture_open);
			al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
			al_draw_bitmap(icon_texture, 0, 0, 0);
			VideoA5_OpenBuildingIcons(icon_texture_open);
			VideoA5_DrawIconPadding(icon_texture_open, connect);
		}

		VideoA5_DrawIconPadding(icon_texture, connect);
		free(connect);

		memcpy(buf, backup, WINDOW_W * WINDOW_H);
		memcpy(GFX_Screen_Get_ByIndex(SCREEN_1), backup1, SCREEN_WIDTH * SCREEN_HEIGHT);
	}

	free(backup);
	free(backup1);

	al_restore_state(&state);
	Widget_SetCurrentWidget(old_widget);
	GFX_Screen_SetActive(oldScreenID);

	if (g_playerHouseID < HOUSE_NEUTRAL)
		GUI_Palette_CreateRemap(g_playerHouseID);
}

void
VideoA5_RebuildHousePalette(enum HouseType houseID)
{
	VideoA5_RebuildPlayerHouse();

	GUI_Palette_CreateRemap(houseID);

	if (g_screenActiveID == SCREEN_0 || g_screenActiveID == SCREEN_1 || g_screenActiveID == SCREEN_2 || g_screenActiveID == SCREEN_3) {
		GUI_Palette_RemapScreen(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, g_screenActiveID, g_remap);
	}
}

/*--------------------------------------------------------------*/

/* Copies of a shape or an icon in bitmaps of their own: the remains of the dead
 * are worn away pixel by pixel, which the shared textures cannot be.
 */
static ALLEGRO_BITMAP *
VideoA5_CopyRegion(ALLEGRO_BITMAP *src, int sx, int sy, int w, int h)
{
	ALLEGRO_STATE state;
	ALLEGRO_TRANSFORM identity;

	al_store_state(&state, ALLEGRO_STATE_TARGET_BITMAP | ALLEGRO_STATE_BLENDER | ALLEGRO_STATE_TRANSFORM | ALLEGRO_STATE_NEW_BITMAP_PARAMETERS);
	al_set_new_bitmap_flags(ALLEGRO_VIDEO_BITMAP);

	ALLEGRO_BITMAP *dst = al_create_bitmap(w, h);

	if (dst != NULL) {
		al_set_target_bitmap(dst);
		al_identity_transform(&identity);
		al_use_transform(&identity);
		al_clear_to_color(al_map_rgba(0, 0, 0, 0));
		al_set_blender(ALLEGRO_ADD, ALLEGRO_ONE, ALLEGRO_ZERO);
		al_draw_bitmap_region(src, sx, sy, w, h, 0, 0, 0);
	}

	al_restore_state(&state);
	return dst;
}

ALLEGRO_BITMAP *
VideoA5_CopyShape(enum ShapeID shapeID, enum HouseType houseID)
{
	if (shapeID >= SHAPEID_MAX || houseID >= HOUSE_NEUTRAL)
		return NULL;

	ALLEGRO_BITMAP *bmp = (s_shape[shapeID][houseID] != NULL) ? s_shape[shapeID][houseID] : s_shape[shapeID][HOUSE_HARKONNEN];

	if (bmp == NULL)
		return NULL;

	return VideoA5_CopyRegion(bmp, 0, 0, al_get_bitmap_width(bmp), al_get_bitmap_height(bmp));
}

ALLEGRO_BITMAP *
VideoA5_CopyIcon(uint16 iconID, enum HouseType houseID)
{
	if (iconID >= ICONID_MAX || houseID >= HOUSE_NEUTRAL || icon_texture == NULL)
		return NULL;

	const IconCoord *coord = &s_icon[iconID][houseID];

	if (coord->sx == 0 && coord->sy == 0)
		return NULL;

	return VideoA5_CopyRegion(icon_texture, coord->sx, coord->sy, TILE_SIZE, TILE_SIZE);
}
