/* cinterface.c - blueMSX behind Chimera's guest ABI.
 *
 * blueMSX-libretro's own libretro.c is kept whole, and this file is its
 * frontend: it answers libretro.c's questions (the settings, the system
 * folder, the pixel format), takes its picture and sound, and calls
 * retro_load_game and retro_run as any libretro frontend does. Two hooks
 * (patches/0001) let it set the machine's controls directly and hear each
 * read of them. The machine's files are memfs.c's, in the guest's memory.
 *
 * Four machines, each with the user's BIOS, and the same three with C-BIOS,
 * the free BIOS built into the package: the MSX, MSX2, MSX2+ and MSX
 * turbo R, as blueMSX's generic machine descriptions make them (setting
 * "machine"). A project holds a cartridge, two disks and a tape, any of
 * them or none.
 *
 * This file compiles unchanged for the guest (miniBox's emulibc) and for
 * the native reference build (native-shim/emulibc.h). The core test script
 * is the comparison of those two.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <emulibc.h>
#include <waterbox_settings.h>
#include <waterbox_slots.h>

#include "libretro.h"
#include "Board.h"
#include "R800.h"
#include "InputEvent.h"
#include "SlotManager.h"
#include "Actions.h"
#include "VDP.h"
#include "FrameBuffer.h"
#include "unzip.h"

#include "embedded.h"
#include "memfs.h"

/* this core's windows in Chimera's Emulator menu: miniBox's ready-made Export
 * Save Data and CPU Registers, built on its exports (Chimera has no tool of
 * its own for a core, Chimera issue 610) */
#define WBX_WINDOWS_IMPLEMENTATION
#include <waterbox_windows.h>

/* A text a person reads is a key of languages/en.json, each of its
 * arguments after a TEXT_ARG (Chimera's docs/translations.md). */
#define TEXT_ARG "\x1f"

/* ---- patches/0001 -------------------------------------------------------- */
extern void (*bluemsx_input_hook)(int *events);
extern void (*bluemsx_input_read_hook)(void);
extern void rtcSetStartTime(long long seconds);
extern UInt8 *msxGetRam(UInt32 *size);
extern UInt8 *vdpGetVram(int *size);
extern BoardInfo boardInfo;

/* ---- the wire: waterbox.config's button order ----------------------------
 * 0 Reset; 1-6 joystick 1 (Up, Down, Left, Right, Button 1, Button 2);
 * 7-12 joystick 2; from 13 the keyboard, blueMSX's key codes 1 to 93 in
 * order (EC_F1 ... EC_PRINT, InputEvent.h): wire index 12 + code. */
#define BTN_RESET 0
#define BTN_JOY1 1
#define BTN_JOY2 7
#define JOY_BUTTONS 6
#define BTN_KEYS 12 /* + key code, 1..93 */
#define KEY_COUNT 93
#define BTN_COUNT (BTN_KEYS + KEY_COUNT + 1) /* 106 */

static uint8_t g_buttons[BTN_COUNT];
/* the Reset button acts when pressed; what it was last frame is the
 * machine's (a savestate carries it) */
static uint8_t g_resetHeld;

static int g_inited;
static char g_loadError[512];

/* ---- the machines -------------------------------------------------------- */
#define FW_DIR "/sys/Machines/Shared Roms/"

static const char *const kFirmware[] = {
	"MSX.rom", "MSX2.rom", "MSX2EXT.rom", "MSX2P.rom", "MSX2PEXT.rom", "MSX2PMUS.rom",
	"MSXTR.ROM", "MSXTREXT.ROM", "MSXTRMUS.ROM", "MSXTROPT.ROM", "KANJI.rom",
	"MSXKANJI.rom", "MSXDOS23.ROM", "XBASIC2.rom", "MOONSOUND.rom", "PHILIPSDISK.rom",
	"PANASONICDISK.rom",
};
#define FW_COUNT ((int)(sizeof kFirmware / sizeof kFirmware[0]))

static const struct
{
	const char *setting;  /* the value of the setting "machine" */
	const char *name;     /* blueMSX's machine (system/bluemsx/Machines) */
	const char *firmware; /* what its description names, comma separated */
} kMachines[] = {
	{ "msx", "MSX", "MSX.rom,PHILIPSDISK.rom" },
	{ "msx2", "MSX2", "MSX2.rom,MSX2EXT.rom,MSX2PMUS.rom,PHILIPSDISK.rom,XBASIC2.rom,MOONSOUND.rom" },
	{ "msx2plus", "MSX2+", "MSX2P.rom,MSX2PEXT.rom,MSX2PMUS.rom,KANJI.rom,MSXKANJI.rom,PANASONICDISK.rom,XBASIC2.rom,MOONSOUND.rom" },
	{ "turbor", "MSXturboR", "MSXTR.ROM,MSXTREXT.ROM,MSXTRMUS.ROM,MSXTROPT.ROM,KANJI.rom,MSXKANJI.rom,MSXDOS23.ROM,XBASIC2.rom,MOONSOUND.rom" },
	{ "msx-cbios", "MSX - C-BIOS", "" },
	{ "msx2-cbios", "MSX2 - C-BIOS", "" },
	{ "msx2plus-cbios", "MSX2+ - C-BIOS", "" },
};
#define MACHINE_COUNT ((int)(sizeof kMachines / sizeof kMachines[0]))
static int g_machine;

/* ---- settings, as libretro.c asks for them --------------------------------
 * Each of libretro.c's variables, and its value for this project. Those
 * the core always sets one way are fixed here: the clock chip runs from the
 * project's start, not the host's clock; no floppy sounds; no keyboard for
 * the ColecoVision; no F12 reset; no IDE hard disk. */
static char g_vars[16][2][64];
static int g_varCount;

static void set_var(const char *key, const char *value)
{
	snprintf(g_vars[g_varCount][0], sizeof g_vars[0][0], "%s", key);
	snprintf(g_vars[g_varCount][1], sizeof g_vars[0][1], "%s", value);
	g_varCount++;
}

static void setting_str(const char *key, char *buf, int size, const char *dflt)
{
	snprintf(buf, (size_t)size, "%s", dflt);
	wbx_setting_str(key, buf, size);
}

static int read_settings(void)
{
	char v[64];
	g_varCount = 0;

	setting_str("machine", v, sizeof v, "msx2");
	g_machine = -1;
	for (int i = 0; i < MACHINE_COUNT; i++)
		if (!strcmp(v, kMachines[i].setting))
			g_machine = i;
	if (g_machine < 0)
	{
		snprintf(g_loadError, sizeof g_loadError, "error.machine_unknown" TEXT_ARG "%s", v);
		return 0;
	}
	set_var("bluemsx_msxtype", kMachines[g_machine].name);

	setting_str("region", v, sizeof v, "auto");
	set_var("bluemsx_vdp_synctype", !strcmp(v, "pal") ? "50Hz" : !strcmp(v, "ntsc") ? "60Hz" : "Auto");

	setting_str("mapper", v, sizeof v, "auto");
	set_var("bluemsx_cartmapper", !strcmp(v, "auto") ? "Auto" : v);

	setting_str("soundCartridge", v, sizeof v, "none");
	set_var("bluemsx_additional_cart", !strcmp(v, "none") ? "disabled" : v);

	set_var("bluemsx_ym2413_enable", wbx_setting_bool("msxMusic", 1) ? "enabled" : "disabled");
	set_var("bluemsx_nospritelimits", wbx_setting_bool("noSpriteLimit", 0) ? "ON" : "OFF");

	setting_str("border", v, sizeof v, "full");
	set_var("bluemsx_overscan", !strcmp(v, "cropped") ? "enabled" : !strcmp(v, "croppedMsx2") ? "MSX2" : "disabled");

	set_var("bluemsx_rtc_source", "fixed epoch");
	set_var("bluemsx_auto_rewind_cas", "ON");
	set_var("bluemsx_sound_io_enable", "disabled");
	set_var("use_keyboard_for_coleco", "disabled");
	set_var("patch_coleco_rom", "disabled");
	set_var("hard_reset_f12", "disabled");
	set_var("bluemsx_sunriseide_enable", "disabled");
	return 1;
}

/* ---- the libretro frontend ----------------------------------------------- */
static const uint16_t *g_frame;
static unsigned g_fw, g_fh;
static size_t g_fpitch;

#define VIDEO_W 640
#define VIDEO_H 480
/* The picture handed to Chimera and its size are in no state: a frame run
 * without drawing, as a Turbo seek runs it, leaves them as they were, so a
 * state stored after one held the last picture drawn and was not the same
 * bytes as one stored after the same frames drawn (Chimera's
 * --check-turbo-states). Nothing reads them back: each frame drawn converts
 * the whole picture again from blueMSX's frame buffer, which stays in the
 * state. */
ECL_INVISIBLE static uint32_t g_video[VIDEO_W * VIDEO_H];
ECL_INVISIBLE static int g_vwidth = 272, g_vheight = 240;
/* Turbo: the frontend's choice for the moment, not part of the machine. */
ECL_INVISIBLE static int g_render = 1;

#define AUDIO_MAX 4096 /* stereo frames */
static int16_t g_audio[AUDIO_MAX * 2];
static int g_audioFrames;

static int g_inputRead;
ECL_INVISIBLE static uintptr_t (*g_inputPoll)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static void log_printf(enum retro_log_level level, const char *fmt, ...)
{
	if (level < RETRO_LOG_WARN)
		return;
	va_list ap;
	va_start(ap, fmt);
	fprintf(stderr, "[blueMSX] ");
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

static bool environment(unsigned cmd, void *data)
{
	switch (cmd)
	{
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = log_printf;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE:
	{
		struct retro_variable *var = (struct retro_variable *)data;
		for (int i = 0; i < g_varCount; i++)
			if (!strcmp(var->key, g_vars[i][0]))
			{
				var->value = g_vars[i][1];
				return true;
			}
		var->value = NULL;
		return false;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
		*(const char **)data = "/sys";
		return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = "/save";
		return true;
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
		return true;
	/* said, and nothing to do with them here */
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
	case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
	case RETRO_ENVIRONMENT_SET_VARIABLES:
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
	case RETRO_ENVIRONMENT_SET_MESSAGE:
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
		return true;
	/* not offered: the file layer's last stop is memfs.c anyway, the
	 * options come as plain variables, there is no disk-swap menu */
	default:
		return false;
	}
}

static void video_refresh(const void *data, unsigned width, unsigned height, size_t pitch)
{
	g_frame = (const uint16_t *)data;
	g_fw = width;
	g_fh = height;
	g_fpitch = pitch;
}

static size_t audio_batch(const int16_t *data, size_t frames)
{
	if (frames > (size_t)(AUDIO_MAX - g_audioFrames))
		frames = (size_t)(AUDIO_MAX - g_audioFrames);
	memcpy(g_audio + g_audioFrames * 2, data, frames * 2 * sizeof(int16_t));
	g_audioFrames += (int)frames;
	return frames;
}

static void input_poll(void) {}
/* every control reaches the machine through on_input below instead */
static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)port, (void)device, (void)index, (void)id;
	return 0;
}

/* called by retro_run once a frame, after libretro.c's own mapping */
static void on_input(int *events)
{
	static const int joy1[JOY_BUTTONS] = { EC_JOY1_UP, EC_JOY1_DOWN, EC_JOY1_LEFT, EC_JOY1_RIGHT, EC_JOY1_BUTTON1, EC_JOY1_BUTTON2 };
	static const int joy2[JOY_BUTTONS] = { EC_JOY2_UP, EC_JOY2_DOWN, EC_JOY2_LEFT, EC_JOY2_RIGHT, EC_JOY2_BUTTON1, EC_JOY2_BUTTON2 };
	for (int k = 0; k < JOY_BUTTONS; k++)
	{
		events[joy1[k]] = g_buttons[BTN_JOY1 + k];
		events[joy2[k]] = g_buttons[BTN_JOY2 + k];
	}
	for (int e = EC_JOY1_BUTTON3; e <= EC_JOY1_BUTTON6; e++)
		events[e] = 0;
	for (int e = EC_JOY2_BUTTON3; e <= EC_JOY2_BUTTON6; e++)
		events[e] = 0;
	for (int code = 1; code <= KEY_COUNT; code++)
		events[code] = g_buttons[BTN_KEYS + code];
}

/* every read of the keyboard matrix or a joystick port */
static void on_input_read(void)
{
	g_inputRead = 1;
	if (g_inputPoll)
		g_inputPoll(0, 0, 0, 0, 0, 0);
}

/* blueMSX's mixer asks how long the host has been up, for its level
 * meters: the machine's own time answers (Src/Libretro/Timer.c, which asks
 * the host, is not compiled) */
extern UInt32 *boardSysTime;
UInt32 archGetSystemUpTime(UInt32 frequency)
{
	if (boardSysTime == NULL) /* asked before the machine exists */
		return 0;
	return (UInt32)((uint64_t)boardSystemTime() * frequency / boardFrequency());
}

/* ---- the mounted files --------------------------------------------------- */

static uint8_t *read_whole(const char *name, long *size)
{
	FILE *f = fopen(name, "rb");
	if (f == NULL)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *buf = (uint8_t *)malloc(n > 0 ? (size_t)n : 1);
	if (buf == NULL || (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n))
	{
		fclose(f);
		free(buf);
		return NULL;
	}
	fclose(f);
	*size = n;
	return buf;
}

/* a mounted file, copied into the machine's files at `dir`/<its name> */
static int copy_in(const char *name, const char *dir, char *path, size_t pathsz)
{
	long size = 0;
	uint8_t *data = read_whole(name, &size);
	if (data == NULL)
	{
		snprintf(g_loadError, sizeof g_loadError, "error.not_read" TEXT_ARG "%s", name);
		return 0;
	}
	snprintf(path, pathsz, "%s/%s", dir, name);
	int ok = memfs_add_copy(path, data, size);
	free(data);
	if (!ok)
		snprintf(g_loadError, sizeof g_loadError, "error.not_read" TEXT_ARG "%s", name);
	return ok;
}

static int has_ext(const char *name, const char *ext)
{
	size_t n = strlen(name), e = strlen(ext);
	if (n < e + 1 || name[n - e - 1] != '.')
		return 0;
	for (size_t i = 0; i < e; i++)
		if ((name[n - e + i] | 0x20) != ext[i])
			return 0;
	return 1;
}

/* A zipped cartridge: blueMSX's frontend would pass the zip itself to the
 * cartridge slot, which loads it as a ROM. The first ROM in it (.rom,
 * .mx1, .mx2, .ri, by the order of the zip's directory) is taken out
 * instead, into /game under its own name, and that is the cartridge. */
static int unzip_rom(char *path, size_t pathsz)
{
	unzFile zip = unzOpen(path);
	if (zip == NULL)
	{
		snprintf(g_loadError, sizeof g_loadError, "error.zip_unreadable" TEXT_ARG "%s", strrchr(path, '/') + 1);
		return 0;
	}
	int ok = 0;
	for (int r = unzGoToFirstFile(zip); r == UNZ_OK; r = unzGoToNextFile(zip))
	{
		unz_file_info info;
		char inner[256];
		if (unzGetCurrentFileInfo(zip, &info, inner, sizeof inner, NULL, 0, NULL, 0) != UNZ_OK)
			continue;
		if (!has_ext(inner, "rom") && !has_ext(inner, "mx1") && !has_ext(inner, "mx2") && !has_ext(inner, "ri"))
			continue;
		uint8_t *data = (uint8_t *)malloc(info.uncompressed_size ? info.uncompressed_size : 1);
		if (data != NULL && unzOpenCurrentFile(zip) == UNZ_OK)
		{
			int got = unzReadCurrentFile(zip, data, (unsigned)info.uncompressed_size);
			unzCloseCurrentFile(zip);
			const char *base = strrchr(inner, '/');
			base = base ? base + 1 : inner;
			if (got == (int)info.uncompressed_size)
			{
				snprintf(path, pathsz, "/game/%s", base);
				ok = memfs_add_copy(path, data, (int64_t)got);
			}
		}
		free(data);
		break;
	}
	unzClose(zip);
	if (!ok)
		snprintf(g_loadError, sizeof g_loadError, "error.zip_no_rom");
	return ok;
}

/* the first file of a slot, copied in under /game; 0 when the slot is empty */
static int slot_file(const char *slot, char *path, size_t pathsz)
{
	char name[256];
	if (wbx_slot_count(slot) < 1 || wbx_slot_name(slot, 0, name, sizeof name) == NULL)
		return 0;
	return copy_in(name, "/game", path, pathsz) ? 1 : -1;
}

static int load_firmware(void)
{
	for (int i = 0; i < FW_COUNT; i++)
	{
		long size = 0;
		uint8_t *data = read_whole(kFirmware[i], &size);
		if (data == NULL)
			continue;
		char path[MEMFS_PATH];
		snprintf(path, sizeof path, FW_DIR "%s", kFirmware[i]);
		memfs_add_copy(path, data, size);
		free(data);
	}
	/* blueMSX would build the machine without a missing ROM's device;
	 * refuse instead, naming the file */
	char list[512];
	snprintf(list, sizeof list, "%s", kMachines[g_machine].firmware);
	for (char *id = strtok(list, ","); id != NULL; id = strtok(NULL, ","))
	{
		char path[MEMFS_PATH];
		snprintf(path, sizeof path, FW_DIR "%s", id);
		if (!memfs_exists(path))
		{
			snprintf(g_loadError, sizeof g_loadError, "error.no_firmware" TEXT_ARG "%s", id);
			return 0;
		}
	}
	return 1;
}

/* the second (UTC) the clock chip starts at: the sandbox's clock, which
 * starts where the project says (its clockStart). The native reference
 * has no such clock and takes the sandbox's default, or --clock-start. */
#ifdef CHIMERA_GUEST
static long long clock_start(void) { return (long long)time(NULL); }
#else
long long chimera_native_clock_start = 1495889068LL; /* 2017-05-27 12:44:28 */
static long long clock_start(void) { return chimera_native_clock_start; }
#endif

ECL_EXPORT const char *GetLoadError(void) { return g_loadError; }

ECL_EXPORT int Init(void)
{
	g_loadError[0] = 0;
	if (!read_settings())
		return 0;

	for (int i = 0; i < bluemsx_embedded_count; i++)
	{
		char path[MEMFS_PATH];
		snprintf(path, sizeof path, "/sys/%s", bluemsx_embedded[i].path);
		memfs_add_static(path, bluemsx_embedded[i].data, bluemsx_embedded[i].size);
	}
	if (!load_firmware())
		return 0;

	char cart[MEMFS_PATH], disk1[MEMFS_PATH], disk2[MEMFS_PATH], tape[MEMFS_PATH], save[MEMFS_PATH];
	int hasCart = slot_file("cart", cart, sizeof cart);
	if (hasCart > 0 && has_ext(cart, "zip") && !unzip_rom(cart, sizeof cart))
		return 0;
	int hasDisk1 = slot_file("disk1", disk1, sizeof disk1);
	int hasDisk2 = slot_file("disk2", disk2, sizeof disk2);
	int hasTape = slot_file("tape", tape, sizeof tape);
	if (hasCart < 0 || hasDisk1 < 0 || hasDisk2 < 0 || hasTape < 0)
		return 0;
	/* save data goes back where the machine wrote it, under /save */
	for (int i = 0; i < wbx_slot_count("savedata"); i++)
	{
		char name[256];
		if (wbx_slot_name("savedata", i, name, sizeof name) == NULL || !copy_in(name, "/save", save, sizeof save))
			return 0;
	}
	if (hasDisk2 && !hasDisk1)
	{
		snprintf(g_loadError, sizeof g_loadError, "error.disk2_alone");
		return 0;
	}
	/* C-BIOS has no disk drive and no tape routines: say so rather than
	 * start a machine that ignores the disk or the tape */
	if (strstr(kMachines[g_machine].name, "C-BIOS") && (hasDisk1 || hasDisk2 || hasTape))
	{
		snprintf(g_loadError, sizeof g_loadError, "error.cbios_media");
		return 0;
	}

	retro_set_environment(environment);
	retro_set_video_refresh(video_refresh);
	retro_set_audio_sample_batch(audio_batch);
	retro_set_input_poll(input_poll);
	retro_set_input_state(input_state);
	retro_init();
	rtcSetStartTime(clock_start());
	bluemsx_input_hook = on_input;
	bluemsx_input_read_hook = on_input_read;

	/* libretro.c takes one file and knows it by its extension: the
	 * cartridge, else the first disk, else the tape. The others go into
	 * their drives before the machine's first instruction. */
	struct retro_game_info info;
	memset(&info, 0, sizeof info);
	info.path = hasCart ? cart : hasDisk1 ? disk1 : hasTape ? tape : NULL;
	if (!retro_load_game(info.path ? &info : NULL))
	{
		snprintf(g_loadError, sizeof g_loadError, "error.machine" TEXT_ARG "%s", kMachines[g_machine].name);
		return 0;
	}
	/* libretro.c takes its frame buffer from malloc and the video chip
	 * draws into it a line at a time: before the first frame's lines are
	 * drawn the rest is whatever the memory held. Black instead. */
	memset(frameBufferGetDrawFrame(), 0, FB_MAX_LINE_WIDTH * FB_MAX_LINES * sizeof(uint16_t));

	if (hasCart && hasDisk1)
		boardChangeDiskette(0, disk1, NULL);
	if (hasDisk2)
		boardChangeDiskette(1, disk2, NULL);
	if (hasTape && (hasCart || hasDisk1))
		boardChangeCassette(0, tape, NULL);

	fprintf(stderr, "[bluemsx] %s; cartridge %s, disk %s%s, tape %s\n", kMachines[g_machine].name,
		hasCart ? "yes" : "no", hasDisk1 ? "A" : "none", hasDisk2 ? " and B" : "", hasTape ? "yes" : "no");
	g_inited = 1;
	return 1;
}

ECL_EXPORT void SetButton(int32_t index, int32_t state)
{
	if (index >= 0 && index < BTN_COUNT)
		g_buttons[index] = state != 0;
}

ECL_EXPORT void SetAxis(int32_t index, int32_t value) { (void)index, (void)value; }

static void convert_picture(void)
{
	if (g_frame == NULL)
		return;
	int w = (int)g_fw > VIDEO_W ? VIDEO_W : (int)g_fw;
	int h = (int)g_fh > VIDEO_H ? VIDEO_H : (int)g_fh;
	size_t stride = g_fpitch / sizeof(uint16_t);
	for (int y = 0; y < h; y++)
	{
		const uint16_t *src = g_frame + (size_t)y * stride;
		uint32_t *dst = g_video + (size_t)y * w;
		for (int x = 0; x < w; x++)
		{
			uint32_t p = src[x];
			uint32_t r = (p >> 11) & 0x1f, g = (p >> 5) & 0x3f, b = p & 0x1f;
			r = (r << 3) | (r >> 2);
			g = (g << 2) | (g >> 4);
			b = (b << 3) | (b >> 2);
			dst[x] = 0xff000000u | (r << 16) | (g << 8) | b;
		}
	}
	g_vwidth = w;
	g_vheight = h;
}

ECL_EXPORT void FrameAdvance(uint64_t packed)
{
	(void)packed; /* more than 64 buttons: they come through SetButton */
	if (!g_inited)
		return;
	/* the reset switch: acts when pressed */
	if (g_buttons[BTN_RESET] && !g_resetHeld)
		actionEmuResetSoft();
	g_resetHeld = g_buttons[BTN_RESET];

	g_inputRead = 0;
	g_audioFrames = 0;
	retro_run();
	if (g_render)
		convert_picture();
}

/* Turbo skips the conversion of blueMSX's picture into ours, and nothing
 * else: the video chip still draws every line into its own buffer. */
ECL_EXPORT void SetRenderingEnabled(int on) { g_render = on != 0; }

ECL_EXPORT uint32_t *GetVideoBgra(void) { return g_video; }
ECL_EXPORT int GetVideoWidth(void) { return g_vwidth; }
ECL_EXPORT int GetVideoHeight(void) { return g_vheight; }
ECL_EXPORT int16_t *GetAudio(void) { return g_audio; }
ECL_EXPORT int GetAudioSampleCount(void) { return g_audioFrames; }

/* 21477270 Hz (six times the Z80's clock) over 1368 ticks a line, 262
 * lines at 60 Hz or 313 at 50 Hz: what the video chip is set to now */
ECL_EXPORT int GetVsyncNumerator(void) { return boardFrequency(); }
ECL_EXPORT int GetVsyncDenominator(void)
{
	return VDP_HTICKS * (g_inited && vdpGetRefreshRate() == 50 ? VDP_LINES_PAL : VDP_LINES_NTSC);
}

ECL_EXPORT int InputWasRead(void) { return g_inputRead; }

ECL_EXPORT void SetInputPollCallback(uint64_t fn)
{
	g_inputPoll = (uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))(uintptr_t)fn;
}

/* ---- memory domains: the main RAM (the memory mapper's on an MSX2 and
 * later), then the video RAM */
static const char *domain(int i, uint8_t **ptr, int64_t *size)
{
	if (!g_inited)
		return NULL;
	if (i == 0)
	{
		UInt32 n = 0;
		*ptr = msxGetRam(&n);
		*size = n;
		return *ptr ? "Main RAM" : NULL;
	}
	if (i == 1)
	{
		int n = 0;
		*ptr = vdpGetVram(&n);
		*size = n;
		return *ptr ? "VRAM" : NULL;
	}
	return NULL;
}

ECL_EXPORT int GetMemoryDomainCount(void)
{
	uint8_t *p;
	int64_t s;
	int n = 0;
	while (domain(n, &p, &s) != NULL)
		n++;
	return n;
}
ECL_EXPORT const char *GetMemoryDomainName(int i)
{
	uint8_t *p;
	int64_t s;
	return domain(i, &p, &s);
}
ECL_EXPORT uint8_t *GetMemoryDomainPtr(int i)
{
	uint8_t *p = NULL;
	int64_t s;
	return domain(i, &p, &s) ? p : NULL;
}
ECL_EXPORT int64_t GetMemoryDomainSize(int i)
{
	uint8_t *p;
	int64_t s = 0;
	return domain(i, &p, &s) ? s : 0;
}
ECL_EXPORT int GetMemoryDomainWritable(int i) { (void)i; return 1; }

/* ---- the Z80's address space as the CPU sees it now, read through
 * blueMSX's debugger read (slotPeek: no mapper or device is told) */
static const int64_t kBusRanges[] = { 0, 0x10000, 0, 0 };
ECL_INVISIBLE static uint8_t g_busBuf[0x10000];

ECL_EXPORT int32_t GetBusCount(void) { return g_inited ? 1 : 0; }
ECL_EXPORT const char *GetBusName(int32_t bus) { return bus == 0 ? "System Bus" : ""; }
ECL_EXPORT int64_t GetBusSize(int32_t bus) { return bus == 0 ? 0x10000 : 0; }
ECL_EXPORT int32_t GetBusWritable(int32_t bus) { (void)bus; return 0; }
ECL_EXPORT const int64_t *GetBusRanges(int32_t bus) { return bus == 0 ? kBusRanges : NULL; }
ECL_EXPORT int32_t PeekBus(int32_t bus, int32_t addr)
{
	return bus == 0 && g_inited && addr >= 0 && addr < 0x10000 ? slotPeek(NULL, (UInt16)addr) : 0;
}
ECL_EXPORT void PokeBus(int32_t bus, int32_t addr, int32_t value) { (void)bus, (void)addr, (void)value; }
ECL_EXPORT const uint8_t *ReadBus(int32_t bus, int64_t addr, int32_t len)
{
	if (bus != 0 || !g_inited || addr < 0 || len < 0 || addr + len > 0x10000)
		return NULL;
	for (int32_t i = 0; i < len; i++)
		g_busBuf[i] = slotPeek(NULL, (UInt16)(addr + i));
	return g_busBuf;
}

/* ---- the CPU's registers (the Z80, or the turbo R's R800) ------------- */
static const char *const kRegNames[] = {
	"A", "F", "B", "C", "D", "E", "H", "L", "IX", "IY", "SP", "PC",
	"AF'", "BC'", "DE'", "HL'", "I", "R", "IFF1", "IFF2", "IM",
};
#define REG_COUNT ((int)(sizeof kRegNames / sizeof kRegNames[0]))

ECL_EXPORT int GetRegisterCount(void) { return REG_COUNT; }
ECL_EXPORT const char *GetRegisterName(int i) { return i >= 0 && i < REG_COUNT ? kRegNames[i] : NULL; }
ECL_EXPORT int GetRegisterBits(int i)
{
	if (i < 0 || i >= REG_COUNT)
		return 0;
	if (i <= 7 || i == 16 || i == 17)
		return 8;
	if (i >= 18)
		return i == 20 ? 2 : 1;
	return 16;
}
ECL_EXPORT int64_t GetRegisterValue(int i)
{
	if (!g_inited || boardInfo.cpuRef == NULL)
		return 0;
	CpuRegs *r = &((R800 *)boardInfo.cpuRef)->regs;
	switch (i)
	{
	case 0: return r->AF.B.h;
	case 1: return r->AF.B.l;
	case 2: return r->BC.B.h;
	case 3: return r->BC.B.l;
	case 4: return r->DE.B.h;
	case 5: return r->DE.B.l;
	case 6: return r->HL.B.h;
	case 7: return r->HL.B.l;
	case 8: return r->IX.W;
	case 9: return r->IY.W;
	case 10: return r->SP.W;
	case 11: return r->PC.W;
	case 12: return r->AF1.W;
	case 13: return r->BC1.W;
	case 14: return r->DE1.W;
	case 15: return r->HL1.W;
	case 16: return r->I;
	case 17: return r->R;
	case 18: return r->iff1 ? 1 : 0;
	case 19: return r->iff2 ? 1 : 0;
	case 20: return r->im;
	default: return 0;
	}
}
ECL_EXPORT const char *GetRegisterRoles(void) { return "pc PC\nsp SP\nflags F\n"; }

/* ---- save data: every file the machine wrote under /save - a disk's
 * changed sectors (<disk name>.sav), a cartridge's battery memory, the
 * clock chip's memory - under its own name. Put back through the project's
 * save data slot, it goes back where it was. */
ECL_EXPORT int32_t GetSaveDataFileCount(void) { return g_inited ? memfs_written_count("/save") : 0; }
ECL_EXPORT const char *GetSaveDataFileName(int32_t i)
{
	const uint8_t *d;
	int64_t s;
	return g_inited ? memfs_written("/save", i, &d, &s) : NULL;
}
ECL_EXPORT int64_t GetSaveDataFileSize(int32_t i)
{
	const uint8_t *d;
	int64_t s = 0;
	return g_inited && memfs_written("/save", i, &d, &s) ? s : 0;
}
ECL_EXPORT const uint8_t *GetSaveDataFileBuffer(int32_t i)
{
	const uint8_t *d = NULL;
	int64_t s;
	return g_inited && memfs_written("/save", i, &d, &s) ? d : NULL;
}
