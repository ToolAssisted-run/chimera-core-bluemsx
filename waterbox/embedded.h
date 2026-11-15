/* embedded.h - the free files built into the core (embed-files.py). */
#ifndef EMBEDDED_H
#define EMBEDDED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct embedded_file
{
	const char *path; /* below the system folder, e.g. Machines/MSX/config.ini */
	const uint8_t *data;
	long size;
};

extern const struct embedded_file bluemsx_embedded[];
extern const int bluemsx_embedded_count;

#ifdef __cplusplus
}
#endif

#endif
