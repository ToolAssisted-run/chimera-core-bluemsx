/* memfs.h - the machine's files, in its own memory (memfs.c). */
#ifndef MEMFS_H
#define MEMFS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MEMFS_PATH 512
#define MEMFS_DIR_MAX 256

/* a file whose bytes are not copied until the machine writes it */
void memfs_add_static(const char *path, const uint8_t *data, int64_t size);
/* a file copied in */
int memfs_add_copy(const char *path, const uint8_t *data, int64_t size);
int memfs_exists(const char *path);
/* files under `dir` the machine has written since Init; the name returned
 * is the path below `dir` */
int memfs_written_count(const char *dir);
const char *memfs_written(const char *dir, int n, const uint8_t **data, int64_t *size);

#ifdef __cplusplus
}
#endif

#endif
