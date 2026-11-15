/* gate-harness.h - the shared half of run-native.c and run-wbx.c.
 *
 * One input-and-digest loop over an abstract core interface, so the native
 * reference and the sandboxed core run exactly the same schedule and print
 * the same digests: the picture, the sound, the lag frames and every memory
 * domain. The two drivers differ only in how they reach the exports.
 *
 * The wire (waterbox.config's button order): 0 Reset; 1-6 joystick 1's Up,
 * Down, Left, Right, Button 1, Button 2; 7-12 joystick 2's; 13-105 the
 * keyboard, wire 12 + blueMSX's key code (1 F1 ... 69 SPACE ... 93 PRINT).
 */
#ifndef GATE_HARNESS_H
#define GATE_HARNESS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GATE_BTN_COUNT 106
#define GATE_JOY1 1
#define GATE_JOY2 7
#define GATE_JOY_BUTTONS 6
#define GATE_KEYS 12 /* + key code */
#define GATE_KEY_SHIFT 53

struct gate_core
{
	int (*init)(void);
	const char *(*load_error)(void);
	void (*set_button)(int32_t index, int32_t state);
	void (*frame)(void);
	const uint32_t *(*video)(int *w, int *h);
	const int16_t *(*audio)(int *n);
	int (*input_was_read)(void);
	int (*domain_count)(void);
	const char *(*domain_name)(int i);
	const uint8_t *(*domain_ptr)(int i);
	int64_t (*domain_size)(int i);
	int (*vsync_numerator)(void);
	int (*vsync_denominator)(void);
	int32_t (*savedata_count)(void);
	const char *(*savedata_name)(int32_t i);
	int64_t (*savedata_size)(int32_t i);
	const uint8_t *(*savedata_buffer)(int32_t i);
	/* optional per-frame hook (the rerecord test); may be NULL */
	void (*pre_frame)(void);
	/* turn the core's drawing on and off (the turbo test) */
	void (*set_rendering)(int on);
};

struct gate_opts
{
	long frames;
	int exercise;          /* drive joystick 1 with a deterministic pattern */
	int exercisePad2;      /* and joystick 2 with a shifted one */
	int exerciseKeys;      /* press keyboard keys, one at a time */
	const char *hold;      /* wire indexes held on every frame, "3,8" */
	long tapWire, tapPeriod; /* press a wire 4 frames in every tapPeriod (from frame tapPeriod) */
	const char *type;      /* text typed on the keyboard from frame typeAt */
	long typeAt;
	long resetAt;          /* press Reset on this frame (-1: never) */
	long long clockStart;  /* the second the clock starts at (-1: default) */
	const char *screenshotPath;
	long screenshotAt;     /* the frame to save (-1: the last) */
	const char *dumpDomain;
	const char *dumpPath;
	const char *savedataDir;
	int turbo;
	long turboSettle;
};

static uint64_t gate_fnv(uint64_t h, const void *p, size_t n)
{
	const uint8_t *b = (const uint8_t *)p;
	if (!h) h = 1469598103934665603ULL;
	for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
	return h;
}

/* A deterministic pattern over one joystick's 6 controls. Opposite
 * directions held together are dropped: no real joystick makes them. */
static void gate_exercise_joy(long frame, uint8_t *joy)
{
	/* change every 4 frames, so a program polling once a frame sees each state */
	uint64_t x = ((uint64_t)(frame / 4)) * 6364136223846793005ULL + 1442695040888963407ULL;
	x ^= x >> 29;
	for (int k = 0; k < GATE_JOY_BUTTONS; k++)
		joy[k] = (x >> (k + 3)) & 1;
	if (joy[0] && joy[1]) joy[1] = 0;
	if (joy[2] && joy[3]) joy[3] = 0;
}

/* the blueMSX key code of a character on the international MSX keyboard,
 * with *shift set when it needs SHIFT; 0 for one this cannot type */
static int gate_key_of(char c, int *shift)
{
	static const int letters[26] = { 41, 58, 56, 43, 29, 44, 45, 46, 34, 47, 48, 49, 60,
		59, 35, 36, 27, 30, 42, 31, 33, 57, 28, 55, 32, 54 };
	static const char digits[] = "1234567890";
	static const char shifted[] = "!@#$%^&*()";
	*shift = 0;
	if (c >= 'a' && c <= 'z') c = (char)(c - 32);
	if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
	for (int i = 0; digits[i]; i++) if (c == digits[i]) return 12 + i;
	for (int i = 0; shifted[i]; i++) if (c == shifted[i]) { *shift = 1; return 12 + i; }
	switch (c)
	{
	case ' ': return 69;
	case '\n': case '|': return 39;   /* RETURN ('|' in a shell argument) */
	case '-': return 22;
	case ',': return 61;
	case '.': return 62;
	case '/': return 63;
	case ';': return 50;
	case ':': *shift = 1; return 50;
	case '\'': return 51;
	case '"': *shift = 1; return 51;
	default: return 0;
	}
}

static int gate_write_tga(const char *path, const uint32_t *bgra, int w, int h)
{
	FILE *f = fopen(path, "wb");
	if (!f) return 0;
	uint8_t hdr[18] = { 0 };
	hdr[2] = 2;
	hdr[12] = w & 0xff; hdr[13] = (w >> 8) & 0xff;
	hdr[14] = h & 0xff; hdr[15] = (h >> 8) & 0xff;
	hdr[16] = 32;
	hdr[17] = 0x20;
	fwrite(hdr, 1, 18, f);
	fwrite(bgra, 4, (size_t)w * h, f);
	fclose(f);
	return 1;
}

static int gate_run(const struct gate_core *c, const struct gate_opts *o)
{
	if (c->init() != 1)
	{
		fprintf(stderr, "Init failed: %s\n", c->load_error ? c->load_error() : "?");
		return 1;
	}

	uint8_t held[GATE_BTN_COUNT];
	memset(held, 0, sizeof held);
	if (o->hold)
	{
		const char *s = o->hold;
		while (*s)
		{
			long i = strtol(s, (char **)&s, 10);
			if (i >= 0 && i < GATE_BTN_COUNT) held[i] = 1;
			while (*s == ',') s++;
		}
	}

	const long frames = o->frames;
	const long tail = frames / 2;
	const long hashFrom = tail + o->turboSettle;
	uint64_t vh = 0, th = 0, ah = 0;
	long lag = 0, samples = 0;
	uint8_t buttons[GATE_BTN_COUNT];
	uint8_t prev[GATE_BTN_COUNT];
	memset(prev, 0, sizeof prev);

	for (long f = 0; f < frames; f++)
	{
		memcpy(buttons, held, sizeof buttons);
		if (o->exercise)
			gate_exercise_joy(f, &buttons[GATE_JOY1]);
		if (o->exercisePad2)
			gate_exercise_joy(f + 7919, &buttons[GATE_JOY2]);
		if (o->exerciseKeys && (f % 8) < 3 && f >= 60)
		{
			/* one key down for three frames in every eight, walking the
			 * keyboard's first 70 codes (F1 to SPACE) */
			long n = (f / 8) % 70;
			buttons[GATE_KEYS + 1 + n] = 1;
		}
		if (o->type && f >= o->typeAt)
		{
			/* a character every 8 frames, held for 4 */
			long k = (f - o->typeAt) / 8;
			if (k < (long)strlen(o->type) && (f - o->typeAt) % 8 < 4)
			{
				int shift = 0, code = gate_key_of(o->type[k], &shift);
				if (code) buttons[GATE_KEYS + code] = 1;
				if (shift) buttons[GATE_KEYS + GATE_KEY_SHIFT] = 1;
			}
		}
		if (o->tapPeriod > 0 && f >= o->tapPeriod && f % o->tapPeriod < 4 && o->tapWire >= 0 && o->tapWire < GATE_BTN_COUNT)
			buttons[o->tapWire] = 1;
		if (f == o->resetAt) buttons[0] = 1;

		if (o->turbo)
			c->set_rendering(f >= tail);

		if (c->pre_frame)
			c->pre_frame();

		for (int i = 0; i < GATE_BTN_COUNT; i++)
		{
			if (buttons[i] != prev[i])
				c->set_button(i, buttons[i]);
			prev[i] = buttons[i];
		}

		c->frame();

		int w = 0, h = 0, n = 0;
		const uint32_t *video = c->video(&w, &h);
		const int16_t *audio = c->audio(&n);
		vh = gate_fnv(vh, &w, sizeof w);
		vh = gate_fnv(vh, &h, sizeof h);
		vh = gate_fnv(vh, video, (size_t)w * h * 4);
		if (f >= hashFrom)
		{
			th = gate_fnv(th, &w, sizeof w);
			th = gate_fnv(th, &h, sizeof h);
			th = gate_fnv(th, video, (size_t)w * h * 4);
		}
		ah = gate_fnv(ah, &n, sizeof n);
		ah = gate_fnv(ah, audio, (size_t)n * 2 * sizeof(int16_t));
		samples += n;
		if (!c->input_was_read())
			lag++;

		if (o->screenshotPath && f == (o->screenshotAt >= 0 ? o->screenshotAt : frames - 1))
			gate_write_tga(o->screenshotPath, video, w, h);
	}

	printf("frames=%ld\n", frames);
	printf("vsync=%d/%d\n", c->vsync_numerator(), c->vsync_denominator());
	printf("videoHash=%016llx\n", (unsigned long long)vh);
	printf("tailVideoHash=%016llx\n", (unsigned long long)th);
	printf("audioHash=%016llx\n", (unsigned long long)ah);
	printf("audioSamples=%ld\n", samples);
	printf("lagFrames=%ld\n", lag);
	int nd = c->domain_count();
	for (int i = 0; i < nd; i++)
	{
		uint64_t dh = gate_fnv(0, c->domain_ptr(i), (size_t)c->domain_size(i));
		printf("domain[%s]=%016llx\n", c->domain_name(i), (unsigned long long)dh);
	}
	if (o->savedataDir)
	{
		int32_t count = c->savedata_count();
		printf("savedataFiles=%d\n", count);
		for (int32_t i = 0; i < count; i++)
		{
			char path[4096];
			snprintf(path, sizeof path, "%s/%s", o->savedataDir, c->savedata_name(i));
			FILE *f = fopen(path, "wb");
			if (!f) { perror(path); return 1; }
			fwrite(c->savedata_buffer(i), 1, (size_t)c->savedata_size(i), f);
			fclose(f);
		}
	}
	if (o->dumpDomain && o->dumpPath)
	{
		for (int i = 0; i < nd; i++)
		{
			if (strcmp(c->domain_name(i), o->dumpDomain) != 0)
				continue;
			FILE *f = fopen(o->dumpPath, "wb");
			if (!f) { perror(o->dumpPath); return 1; }
			fwrite(c->domain_ptr(i), 1, (size_t)c->domain_size(i), f);
			fclose(f);
			return 0;
		}
		fprintf(stderr, "no such domain to dump: %s\n", o->dumpDomain);
		return 1;
	}
	return 0;
}

static int gate_parse_opts(int argc, char **argv, int first, struct gate_opts *o)
{
	memset(o, 0, sizeof *o);
	o->frames = 600;
	o->resetAt = -1;
	o->clockStart = -1;
	o->screenshotAt = -1;
	o->tapWire = -1;
	for (int i = first; i < argc; i++)
	{
		if (!strcmp(argv[i], "--frames") && i + 1 < argc) o->frames = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--exercise")) o->exercise = 1;
		else if (!strcmp(argv[i], "--exercise-pad2")) o->exercisePad2 = 1;
		else if (!strcmp(argv[i], "--exercise-keys")) o->exerciseKeys = 1;
		else if (!strcmp(argv[i], "--hold") && i + 1 < argc) o->hold = argv[++i];
		else if (!strcmp(argv[i], "--type") && i + 2 < argc) { o->typeAt = strtol(argv[++i], 0, 0); o->type = argv[++i]; }
		else if (!strcmp(argv[i], "--tap") && i + 2 < argc) { o->tapWire = strtol(argv[++i], 0, 0); o->tapPeriod = strtol(argv[++i], 0, 0); }
		else if (!strcmp(argv[i], "--reset-at") && i + 1 < argc) o->resetAt = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--clock-start") && i + 1 < argc) o->clockStart = strtoll(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) o->screenshotPath = argv[++i];
		else if (!strcmp(argv[i], "--screenshot-at") && i + 1 < argc) o->screenshotAt = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--dump-domain") && i + 2 < argc) { o->dumpDomain = argv[++i]; o->dumpPath = argv[++i]; }
		else if (!strcmp(argv[i], "--savedata-out") && i + 1 < argc) o->savedataDir = argv[++i];
		else if (!strcmp(argv[i], "--turbo")) o->turbo = 1;
		else if (!strcmp(argv[i], "--turbo-settle") && i + 1 < argc) o->turboSettle = strtol(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--rerecord")) ; /* run-wbx's */
		else { fprintf(stderr, "unknown argument %s\n", argv[i]); return 0; }
	}
	return 1;
}

#endif /* GATE_HARNESS_H */
