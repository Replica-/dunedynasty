/* hdr_a5.c
 *
 * HDR output on Windows.
 *
 * The game draws in plain 8-bit colour with OpenGL.  On a display in HDR mode
 * Windows shows such a picture with its white at the "SDR content brightness",
 * which is far below what the display can do, so the game looks dim.
 *
 * Here the finished frame is handed to a DXGI swap chain in linear scRGB
 * (1.0 = 80 nits) instead of being flipped by OpenGL.  Colours keep their hue;
 * they are shown at a brightness picked in the video options, and the brighter
 * a colour is, the more it is lifted, up to the peak of the display.
 *
 * Nothing changes on a display which is not in HDR mode, nor if anything that
 * is needed (Direct3D 11, WGL_NV_DX_interop) is missing.
 */

#include <stdbool.h>
#include "hdr_a5.h"

int g_hdr_mode = HDR_NORMAL;

#ifndef _WIN32

bool HdrA5_Available(void) { return false; }
bool HdrA5_Flip(ALLEGRO_DISPLAY *display) { (void)display; return false; }
void HdrA5_Uninit(void) {}

#else

/* Functions of DLLs and OpenGL extensions are looked up by name. */
#pragma GCC diagnostic ignored "-Wpedantic"

#define COBJMACROS
#include <allegro5/allegro_windows.h>
#include <windows.h>
#include <initguid.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "../common_a5.h"
#include "video_a5.h"

/* How often to look whether the display changed, in frames. */
#define HDR_CHECK_FRAMES 60

static struct {
	bool failed;
	int countdown;

	/* The display the window is on. */
	HMONITOR monitor;
	bool monitorHDR;
	float white;                    /* Brightness of SDR white, in nits. */
	float peak;                     /* Brightest the display can do, in nits. */

	IDXGIFactory2 *factory;
	ID3D11Device *device;
	ID3D11DeviceContext *context;
	IDXGISwapChain3 *swapchain;
	ID3D11Texture2D *texture;       /* Drawn to by OpenGL. */
	int w, h;

	HANDLE interop;
	HANDLE object;
	GLuint gltexture;               /* The same texture, for OpenGL. */
	GLuint frame;                   /* Copy of the finished frame. */
	GLuint fbo;
	GLuint program;
	GLint uniGain;
} s_hdr;

static PFNWGLDXOPENDEVICENVPROC p_wglDXOpenDevice;
static PFNWGLDXCLOSEDEVICENVPROC p_wglDXCloseDevice;
static PFNWGLDXREGISTEROBJECTNVPROC p_wglDXRegisterObject;
static PFNWGLDXUNREGISTEROBJECTNVPROC p_wglDXUnregisterObject;
static PFNWGLDXLOCKOBJECTSNVPROC p_wglDXLockObjects;
static PFNWGLDXUNLOCKOBJECTSNVPROC p_wglDXUnlockObjects;
static PFNGLACTIVETEXTUREPROC p_glActiveTexture;
static PFNGLGENFRAMEBUFFERSPROC p_glGenFramebuffers;
static PFNGLDELETEFRAMEBUFFERSPROC p_glDeleteFramebuffers;
static PFNGLBINDFRAMEBUFFERPROC p_glBindFramebuffer;
static PFNGLFRAMEBUFFERTEXTURE2DPROC p_glFramebufferTexture2D;
static PFNGLCHECKFRAMEBUFFERSTATUSPROC p_glCheckFramebufferStatus;
static PFNGLCREATESHADERPROC p_glCreateShader;
static PFNGLSHADERSOURCEPROC p_glShaderSource;
static PFNGLCOMPILESHADERPROC p_glCompileShader;
static PFNGLDELETESHADERPROC p_glDeleteShader;
static PFNGLCREATEPROGRAMPROC p_glCreateProgram;
static PFNGLDELETEPROGRAMPROC p_glDeleteProgram;
static PFNGLATTACHSHADERPROC p_glAttachShader;
static PFNGLLINKPROGRAMPROC p_glLinkProgram;
static PFNGLGETPROGRAMIVPROC p_glGetProgramiv;
static PFNGLUSEPROGRAMPROC p_glUseProgram;
static PFNGLGETUNIFORMLOCATIONPROC p_glGetUniformLocation;
static PFNGLUNIFORM1IPROC p_glUniform1i;
static PFNGLUNIFORM2FPROC p_glUniform2f;

static const char s_vertexSource[] =
	"#version 120\n"
	"varying vec2 uv;\n"
	"void main() {\n"
	"	uv = gl_MultiTexCoord0.xy;\n"
	"	gl_Position = gl_Vertex;\n"
	"}\n";

/* gain.x is what black to mid colours are multiplied by, gain.y what white is. */
static const char s_fragmentSource[] =
	"#version 120\n"
	"uniform sampler2D frame;\n"
	"uniform vec2 gain;\n"
	"varying vec2 uv;\n"
	"void main() {\n"
	"	vec3 c = texture2D(frame, uv).rgb;\n"
	"	c = mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));\n"
	"	float m = max(c.r, max(c.g, c.b));\n"
	"	gl_FragColor = vec4(c * mix(gain.x, gain.y, m * m), 1.0);\n"
	"}\n";

/*--------------------------------------------------------------*/

static bool
HdrA5_LoadFunctions(void)
{
	bool ok = true;

#define LOAD(T, NAME) \
	do { \
		p_##NAME = (T)(void *)wglGetProcAddress(#NAME); \
		if (p_##NAME == NULL) ok = false; \
	} while (0)
#define LOADNV(T, NAME) \
	do { \
		p_##NAME = (T)(void *)wglGetProcAddress(#NAME "NV"); \
		if (p_##NAME == NULL) ok = false; \
	} while (0)

	LOADNV(PFNWGLDXOPENDEVICENVPROC, wglDXOpenDevice);
	LOADNV(PFNWGLDXCLOSEDEVICENVPROC, wglDXCloseDevice);
	LOADNV(PFNWGLDXREGISTEROBJECTNVPROC, wglDXRegisterObject);
	LOADNV(PFNWGLDXUNREGISTEROBJECTNVPROC, wglDXUnregisterObject);
	LOADNV(PFNWGLDXLOCKOBJECTSNVPROC, wglDXLockObjects);
	LOADNV(PFNWGLDXUNLOCKOBJECTSNVPROC, wglDXUnlockObjects);
	LOAD(PFNGLACTIVETEXTUREPROC, glActiveTexture);
	LOAD(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers);
	LOAD(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers);
	LOAD(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer);
	LOAD(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D);
	LOAD(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus);
	LOAD(PFNGLCREATESHADERPROC, glCreateShader);
	LOAD(PFNGLSHADERSOURCEPROC, glShaderSource);
	LOAD(PFNGLCOMPILESHADERPROC, glCompileShader);
	LOAD(PFNGLDELETESHADERPROC, glDeleteShader);
	LOAD(PFNGLCREATEPROGRAMPROC, glCreateProgram);
	LOAD(PFNGLDELETEPROGRAMPROC, glDeleteProgram);
	LOAD(PFNGLATTACHSHADERPROC, glAttachShader);
	LOAD(PFNGLLINKPROGRAMPROC, glLinkProgram);
	LOAD(PFNGLGETPROGRAMIVPROC, glGetProgramiv);
	LOAD(PFNGLUSEPROGRAMPROC, glUseProgram);
	LOAD(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation);
	LOAD(PFNGLUNIFORM1IPROC, glUniform1i);
	LOAD(PFNGLUNIFORM2FPROC, glUniform2f);

#undef LOADNV
#undef LOAD
	return ok;
}

/* The "SDR content brightness" of a display from the Windows settings. */
static float
HdrA5_GetWhiteLevel(const WCHAR *deviceName)
{
	/* DISPLAYCONFIG_SDR_WHITE_LEVEL, which older headers lack. */
	struct {
		DISPLAYCONFIG_DEVICE_INFO_HEADER header;
		ULONG level;
	} sdr;

	float white = 200.0f;
	UINT32 numPaths = 0, numModes = 0;

	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS)
		return white;

	DISPLAYCONFIG_PATH_INFO *paths = calloc(numPaths + 1, sizeof(*paths));
	DISPLAYCONFIG_MODE_INFO *modes = calloc(numModes + 1, sizeof(*modes));

	if (paths != NULL && modes != NULL
			&& QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths, &numModes, modes, NULL) == ERROR_SUCCESS) {
		for (UINT32 i = 0; i < numPaths; i++) {
			DISPLAYCONFIG_SOURCE_DEVICE_NAME name = {
				.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(name), paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id }
			};

			if (DisplayConfigGetDeviceInfo(&name.header) != ERROR_SUCCESS
					|| wcscmp(name.viewGdiDeviceName, deviceName) != 0)
				continue;

			memset(&sdr, 0, sizeof(sdr));
			sdr.header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)11;
			sdr.header.size = sizeof(sdr);
			sdr.header.adapterId = paths[i].targetInfo.adapterId;
			sdr.header.id = paths[i].targetInfo.id;
			if (DisplayConfigGetDeviceInfo(&sdr.header) == ERROR_SUCCESS && sdr.level > 0)
				white = sdr.level * 80.0f / 1000.0f;

			break;
		}
	}

	free(paths);
	free(modes);
	return white;
}

/* Find out about the display the window is on.
 * @param adapter Receives the graphics card it is connected to; to be released.
 */
static void
HdrA5_CheckMonitor(HWND hwnd, IDXGIAdapter1 **adapter)
{
	if (s_hdr.factory != NULL)
		IDXGIFactory2_Release(s_hdr.factory);
	s_hdr.factory = NULL;

	s_hdr.monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
	s_hdr.monitorHDR = false;

	/* Loaded when needed, so that the game does not depend on it. */
	HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
	HRESULT (WINAPI *createFactory)(REFIID, void **) = (dxgi == NULL) ? NULL
		: (HRESULT (WINAPI *)(REFIID, void **))(void *)GetProcAddress(dxgi, "CreateDXGIFactory1");
	if (createFactory == NULL || FAILED(createFactory(&IID_IDXGIFactory2, (void **)&s_hdr.factory))) {
		s_hdr.factory = NULL;
		s_hdr.failed = true;
		return;
	}

	IDXGIAdapter1 *a;
	for (UINT i = 0; IDXGIFactory2_EnumAdapters1(s_hdr.factory, i, &a) == S_OK; i++) {
		IDXGIOutput *output;

		for (UINT k = 0; IDXGIAdapter1_EnumOutputs(a, k, &output) == S_OK; k++) {
			IDXGIOutput6 *output6;
			DXGI_OUTPUT_DESC1 desc;

			if (SUCCEEDED(IDXGIOutput_QueryInterface(output, &IID_IDXGIOutput6, (void **)&output6))) {
				if (SUCCEEDED(IDXGIOutput6_GetDesc1(output6, &desc)) && desc.Monitor == s_hdr.monitor) {
					s_hdr.monitorHDR = (desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
					s_hdr.white = HdrA5_GetWhiteLevel(desc.DeviceName);
					s_hdr.peak = (desc.MaxLuminance >= 100.0f) ? desc.MaxLuminance : 400.0f;

					if (adapter != NULL && *adapter == NULL) {
						IDXGIAdapter1_AddRef(a);
						*adapter = a;
					}
				}
				IDXGIOutput6_Release(output6);
			}
			IDXGIOutput_Release(output);
		}
		IDXGIAdapter1_Release(a);
	}
}

/*--------------------------------------------------------------*/

static void
HdrA5_FreeTextures(void)
{
	if (s_hdr.object != NULL)
		p_wglDXUnregisterObject(s_hdr.interop, s_hdr.object);
	s_hdr.object = NULL;

	if (s_hdr.gltexture != 0)
		glDeleteTextures(1, &s_hdr.gltexture);
	if (s_hdr.frame != 0)
		glDeleteTextures(1, &s_hdr.frame);
	s_hdr.gltexture = 0;
	s_hdr.frame = 0;

	if (s_hdr.texture != NULL)
		ID3D11Texture2D_Release(s_hdr.texture);
	s_hdr.texture = NULL;
}

/* Expects the state of OpenGL to have been saved. */
static bool
HdrA5_MakeTextures(int w, int h)
{
	const D3D11_TEXTURE2D_DESC desc = {
		.Width = w, .Height = h, .MipLevels = 1, .ArraySize = 1,
		.Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
		.SampleDesc = { 1, 0 },
		.Usage = D3D11_USAGE_DEFAULT,
		.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE
	};

	s_hdr.w = w;
	s_hdr.h = h;

	if (FAILED(ID3D11Device_CreateTexture2D(s_hdr.device, &desc, NULL, &s_hdr.texture))) {
		s_hdr.texture = NULL;
		return false;
	}

	glGenTextures(1, &s_hdr.gltexture);
	s_hdr.object = p_wglDXRegisterObject(s_hdr.interop, s_hdr.texture, s_hdr.gltexture, GL_TEXTURE_2D, WGL_ACCESS_WRITE_DISCARD_NV);
	if (s_hdr.object == NULL)
		return false;

	glGenTextures(1, &s_hdr.frame);
	glBindTexture(GL_TEXTURE_2D, s_hdr.frame);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	return true;
}

static bool
HdrA5_MakeProgram(void)
{
	const char *source[2] = { s_vertexSource, s_fragmentSource };
	GLint linked = 0;

	s_hdr.program = p_glCreateProgram();
	for (int i = 0; i < 2; i++) {
		const GLuint shader = p_glCreateShader((i == 0) ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
		p_glShaderSource(shader, 1, &source[i], NULL);
		p_glCompileShader(shader);
		p_glAttachShader(s_hdr.program, shader);
		p_glDeleteShader(shader);
	}

	p_glLinkProgram(s_hdr.program);
	p_glGetProgramiv(s_hdr.program, GL_LINK_STATUS, &linked);
	s_hdr.uniGain = p_glGetUniformLocation(s_hdr.program, "gain");
	return linked;
}

static bool
HdrA5_MakeSwapChain(HWND hwnd)
{
	const DXGI_SWAP_CHAIN_DESC1 desc = {
		.Width = s_hdr.w, .Height = s_hdr.h,
		.Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
		.SampleDesc = { 1, 0 },
		.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
		.BufferCount = 2,
		.Scaling = DXGI_SCALING_STRETCH,
		.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD,
		.AlphaMode = DXGI_ALPHA_MODE_IGNORE
	};
	IDXGISwapChain1 *swapchain;

	if (FAILED(IDXGIFactory2_CreateSwapChainForHwnd(s_hdr.factory, (IUnknown *)s_hdr.device, hwnd, &desc, NULL, NULL, &swapchain)))
		return false;

	IDXGIFactory2_MakeWindowAssociation(s_hdr.factory, hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);

	const HRESULT hr = IDXGISwapChain1_QueryInterface(swapchain, &IID_IDXGISwapChain3, (void **)&s_hdr.swapchain);
	IDXGISwapChain1_Release(swapchain);
	if (FAILED(hr)) {
		s_hdr.swapchain = NULL;
		return false;
	}

	return SUCCEEDED(IDXGISwapChain3_SetColorSpace1(s_hdr.swapchain, DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));
}

/* Expects the state of OpenGL to have been saved.  The swap chain comes last:
 * once a window has one, OpenGL can no longer show anything in it.
 */
static bool
HdrA5_Init(HWND hwnd, IDXGIAdapter1 *adapter, int w, int h)
{
	HMODULE d3d11 = LoadLibraryW(L"d3d11.dll");
	PFN_D3D11_CREATE_DEVICE createDevice = (d3d11 == NULL) ? NULL
		: (PFN_D3D11_CREATE_DEVICE)(void *)GetProcAddress(d3d11, "D3D11CreateDevice");

	if (createDevice == NULL || adapter == NULL || !HdrA5_LoadFunctions())
		return false;

	if (FAILED(createDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &s_hdr.device, NULL, &s_hdr.context)))
		return false;

	/* Do not let frames queue up: the mouse would lag. */
	IDXGIDevice1 *dxgiDevice;
	if (SUCCEEDED(ID3D11Device_QueryInterface(s_hdr.device, &IID_IDXGIDevice1, (void **)&dxgiDevice))) {
		IDXGIDevice1_SetMaximumFrameLatency(dxgiDevice, 1);
		IDXGIDevice1_Release(dxgiDevice);
	}

	s_hdr.interop = p_wglDXOpenDevice(s_hdr.device);
	if (s_hdr.interop == NULL)
		return false;

	p_glGenFramebuffers(1, &s_hdr.fbo);

	return HdrA5_MakeTextures(w, h)
		&& HdrA5_MakeProgram()
		&& HdrA5_MakeSwapChain(hwnd);
}

void
HdrA5_Uninit(void)
{
	if (s_hdr.device != NULL) {
		HdrA5_FreeTextures();
		if (s_hdr.program != 0)
			p_glDeleteProgram(s_hdr.program);
		if (s_hdr.fbo != 0)
			p_glDeleteFramebuffers(1, &s_hdr.fbo);
		if (s_hdr.interop != NULL)
			p_wglDXCloseDevice(s_hdr.interop);
		if (s_hdr.swapchain != NULL)
			IDXGISwapChain3_Release(s_hdr.swapchain);
		ID3D11DeviceContext_Release(s_hdr.context);
		ID3D11Device_Release(s_hdr.device);
	}

	if (s_hdr.factory != NULL)
		IDXGIFactory2_Release(s_hdr.factory);

	memset(&s_hdr, 0, sizeof(s_hdr));
}

/*--------------------------------------------------------------*/

/* Turn the finished frame into linear light, in the texture shared with Direct3D. */
static bool
HdrA5_Convert(float gain, float gainWhite)
{
	p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glReadBuffer(GL_BACK);
	glBindTexture(GL_TEXTURE_2D, s_hdr.frame);
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, s_hdr.w, s_hdr.h);

	if (!p_wglDXLockObjects(s_hdr.interop, 1, &s_hdr.object))
		return false;

	p_glBindFramebuffer(GL_FRAMEBUFFER, s_hdr.fbo);
	p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_hdr.gltexture, 0);
	const bool ok = (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

	if (ok) {
		glDisable(GL_BLEND);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_STENCIL_TEST);
		glDisable(GL_SCISSOR_TEST);
		glDisable(GL_ALPHA_TEST);
		glDisable(GL_CULL_FACE);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
		glViewport(0, 0, s_hdr.w, s_hdr.h);

		p_glUseProgram(s_hdr.program);
		p_glUniform1i(p_glGetUniformLocation(s_hdr.program, "frame"), 0);
		p_glUniform2f(s_hdr.uniGain, gain, gainWhite);

		/* Upside down: OpenGL counts rows from the bottom, Direct3D from the top. */
		glBegin(GL_TRIANGLE_STRIP);
		glTexCoord2f(0.0f, 1.0f); glVertex2f(-1.0f, -1.0f);
		glTexCoord2f(1.0f, 1.0f); glVertex2f( 1.0f, -1.0f);
		glTexCoord2f(0.0f, 0.0f); glVertex2f(-1.0f,  1.0f);
		glTexCoord2f(1.0f, 0.0f); glVertex2f( 1.0f,  1.0f);
		glEnd();
	}

	p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
	p_wglDXUnlockObjects(s_hdr.interop, 1, &s_hdr.object);
	return ok;
}

static bool
HdrA5_Present(void)
{
	ID3D11Texture2D *back;

	if (FAILED(IDXGISwapChain3_GetBuffer(s_hdr.swapchain, 0, &IID_ID3D11Texture2D, (void **)&back)))
		return false;

	ID3D11DeviceContext_CopyResource(s_hdr.context, (ID3D11Resource *)back, (ID3D11Resource *)s_hdr.texture);
	ID3D11Texture2D_Release(back);

	return SUCCEEDED(IDXGISwapChain3_Present(s_hdr.swapchain, 1, 0));
}

/* What dark colours, and white, are multiplied by (1.0 = 80 nits). */
static void
HdrA5_GetGain(float *gain, float *gainWhite)
{
	/* Relative to how bright Windows shows ordinary programs. */
	static const float level[HDR_MODE_MAX][2] = {
		{ 1.0f, 1.0f }, { 1.0f, 2.0f }, { 1.5f, 2.75f }, { 2.0f, 3.5f }
	};
	const int mode = (HDR_OFF <= g_hdr_mode && g_hdr_mode < HDR_MODE_MAX) ? g_hdr_mode : HDR_BRIGHT;

	/* The display left HDR mode since: 1.0 is simply white. */
	if (!s_hdr.monitorHDR) {
		*gain = *gainWhite = 1.0f;
		return;
	}

	/* The scanlines of gfx/post.frag take an eighth of the light, on average. */
	const float lost = (g_gl_post_fx && mode != HDR_OFF) ? 1.14f : 1.0f;

	float white = s_hdr.white * level[mode][1] * lost;
	if (white > s_hdr.peak && mode != HDR_OFF)
		white = (s_hdr.peak > s_hdr.white) ? s_hdr.peak : s_hdr.white;

	float dark = s_hdr.white * level[mode][0] * lost;
	if (dark > white)
		dark = white;

	*gain = dark / 80.0f;
	*gainWhite = white / 80.0f;
}

bool
HdrA5_Available(void)
{
	return s_hdr.monitorHDR && !s_hdr.failed;
}

/* Show the finished frame in HDR.
 * @return False if it is to be shown the ordinary way.
 */
bool
HdrA5_Flip(ALLEGRO_DISPLAY *display)
{
	if (s_hdr.failed || g_headless || !(al_get_display_flags(display) & ALLEGRO_OPENGL))
		return false;

	HWND hwnd = al_get_win_window_handle(display);
	IDXGIAdapter1 *adapter = NULL;

	if (--s_hdr.countdown <= 0) {
		s_hdr.countdown = HDR_CHECK_FRAMES;

		/* HDR was switched on or off, or the window moved to another display. */
		if (s_hdr.factory == NULL || !IDXGIFactory2_IsCurrent(s_hdr.factory)
				|| s_hdr.monitor != MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST))
			HdrA5_CheckMonitor(hwnd, &adapter);
	}

	if (s_hdr.swapchain == NULL && (!s_hdr.monitorHDR || g_hdr_mode == HDR_OFF)) {
		if (adapter != NULL)
			IDXGIAdapter1_Release(adapter);
		return false;
	}

	const int w = al_get_display_width(display);
	const int h = al_get_display_height(display);
	GLint program = 0, fbo = 0, unit = 0;
	bool ok = true;

	/* HDR was picked in the options since. */
	if (s_hdr.swapchain == NULL && adapter == NULL)
		HdrA5_CheckMonitor(hwnd, &adapter);

	glGetIntegerv(GL_CURRENT_PROGRAM, &program);
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
	glPushAttrib(GL_ALL_ATTRIB_BITS);

	if (s_hdr.swapchain == NULL) {
		ok = HdrA5_Init(hwnd, adapter, w, h);
	} else if (w != s_hdr.w || h != s_hdr.h) {
		HdrA5_FreeTextures();
		ok = SUCCEEDED(IDXGISwapChain3_ResizeBuffers(s_hdr.swapchain, 0, w, h, DXGI_FORMAT_UNKNOWN, 0))
			&& HdrA5_MakeTextures(w, h);
	}

	if (ok) {
		float gain, gainWhite;

		p_glActiveTexture(GL_TEXTURE0);
		HdrA5_GetGain(&gain, &gainWhite);
		ok = HdrA5_Convert(gain, gainWhite);
	}

	if (p_glUseProgram != NULL)
		p_glUseProgram(program);
	if (p_glBindFramebuffer != NULL)
		p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	if (p_glActiveTexture != NULL)
		p_glActiveTexture(unit);
	glPopAttrib();

	if (ok)
		ok = HdrA5_Present();

	if (adapter != NULL)
		IDXGIAdapter1_Release(adapter);

	if (!ok) {
		fprintf(stderr, "HDR output is not available; using ordinary output.\n");
		HdrA5_Uninit();
		s_hdr.failed = true;
	}

	return ok;
}

#endif
