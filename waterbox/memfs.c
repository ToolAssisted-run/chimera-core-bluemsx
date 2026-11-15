/* memfs.c - the machine's files, all in its own memory.
 *
 * blueMSX reads and writes every file through libretro-common's file layer
 * (streams/file_stream.c, file/retro_dirent.c, file/file_path_io.c), whose
 * last stop is a set of functions named retro_vfs_*_impl. Upstream defines
 * them in libretro-common/vfs/vfs_implementation.c, on the host's files.
 * This core does not compile that file: these are the same functions, on a
 * table of files kept in the guest's heap. So:
 *
 *   - no file of the host is ever opened, created or changed by the core
 *     (the only host files the guest sees are the project's, mounted
 *     read-only by the sandbox, and memfs copies them in at Init);
 *   - what the machine writes (a disk's changed sectors, a cartridge's
 *     battery memory, the clock chip's memory) lives in the same memory as
 *     the rest of the machine, so a savestate carries it, and it comes out
 *     only through Export Save Data.
 *
 * Paths are absolute, '/' separated, compared without regard to case:
 *   /sys/Machines/...   the machine descriptions, the databases, C-BIOS
 *                       (built in, embedded.c) and the user's BIOS files
 *   /game/<name>        the project's files, by the names they were mounted
 *   /save/<name>        what the machine writes; the project's save data
 * Directories exist wherever a file's path passes through them.
 *
 * Compiled unchanged into the guest and into the native reference.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "memfs.h"

struct memfs_file
{
	char path[MEMFS_PATH];
	const uint8_t *ro;  /* built-in data, until written */
	uint8_t *data;      /* our own copy */
	int64_t size, cap;
	int written;        /* changed by the machine since Init */
};

static struct memfs_file *g_files;
static int g_count, g_capacity;

struct libretro_vfs_implementation_file
{
	int file;           /* index in g_files */
	int64_t pos;
	unsigned mode;
	char path[MEMFS_PATH];
};

struct libretro_vfs_implementation_dir
{
	char names[MEMFS_DIR_MAX][MEMFS_PATH];
	char isdir[MEMFS_DIR_MAX];
	int count, at;
};

typedef struct libretro_vfs_implementation_file vfile;
typedef struct libretro_vfs_implementation_dir vdir;

#define VFS_READ 1
#define VFS_WRITE 2
#define VFS_UPDATE_EXISTING 4
#define VFS_STAT_VALID 1
#define VFS_STAT_DIR 2

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* '/'-separated, no doubled or trailing separator */
static void normalize(const char *in, char *out)
{
	int n = 0;
	for (; *in && n < MEMFS_PATH - 1; in++)
	{
		char c = *in == '\\' ? '/' : *in;
		if (c == '/' && n > 0 && out[n - 1] == '/')
			continue;
		out[n++] = c;
	}
	while (n > 1 && out[n - 1] == '/')
		n--;
	out[n] = 0;
}

static int same(const char *a, const char *b)
{
	while (*a && lower(*a) == lower(*b))
		a++, b++;
	return lower(*a) == lower(*b);
}

/* is `path` inside directory `dir` (any depth)? the rest goes in *rest */
static int under(const char *path, const char *dir, const char **rest)
{
	size_t n = strlen(dir);
	for (size_t i = 0; i < n; i++)
		if (lower(path[i]) != lower(dir[i]))
			return 0;
	if (path[n] != '/')
		return 0;
	*rest = path + n + 1;
	return 1;
}

static int find(const char *raw)
{
	char p[MEMFS_PATH];
	normalize(raw, p);
	if (p[0] != '/')
		return -1;
	for (int i = 0; i < g_count; i++)
		if (same(g_files[i].path, p))
			return i;
	return -1;
}

static int is_dir(const char *raw)
{
	char p[MEMFS_PATH];
	const char *rest;
	normalize(raw, p);
	if (p[0] != '/') /* an empty or relative path is no folder of ours */
		return 0;
	if (!strcmp(p, "/"))
		return 1;
	for (int i = 0; i < g_count; i++)
		if (under(g_files[i].path, p, &rest))
			return 1;
	return 0;
}

static int add(const char *raw)
{
	if (g_count == g_capacity)
	{
		g_capacity = g_capacity ? g_capacity * 2 : 64;
		g_files = (struct memfs_file *)realloc(g_files, (size_t)g_capacity * sizeof *g_files);
	}
	struct memfs_file *f = &g_files[g_count];
	memset(f, 0, sizeof *f);
	normalize(raw, f->path);
	return g_count++;
}

static uint8_t *own(struct memfs_file *f, int64_t need)
{
	if (f->data == NULL || need > f->cap)
	{
		int64_t cap = need > f->cap * 2 ? need : f->cap * 2;
		if (cap < 256)
			cap = 256;
		uint8_t *d = (uint8_t *)malloc((size_t)cap);
		if (d == NULL)
			return NULL;
		memset(d, 0, (size_t)cap);
		const uint8_t *from = f->data ? f->data : f->ro;
		if (from && f->size)
			memcpy(d, from, (size_t)f->size);
		free(f->data);
		f->data = d;
		f->cap = cap;
		f->ro = NULL;
	}
	return f->data;
}

/* ---- what the adapter calls ---------------------------------------------- */

void memfs_add_static(const char *path, const uint8_t *data, int64_t size)
{
	int i = find(path);
	if (i < 0)
		i = add(path);
	free(g_files[i].data);
	g_files[i].data = NULL;
	g_files[i].cap = 0;
	g_files[i].ro = data;
	g_files[i].size = size;
}

int memfs_add_copy(const char *path, const uint8_t *data, int64_t size)
{
	int i = find(path);
	if (i < 0)
		i = add(path);
	struct memfs_file *f = &g_files[i];
	f->ro = NULL;
	f->size = 0;
	if (own(f, size > 0 ? size : 1) == NULL)
		return 0;
	if (size > 0)
		memcpy(f->data, data, (size_t)size);
	f->size = size;
	return 1;
}

int memfs_exists(const char *path) { return find(path) >= 0; }

int memfs_written_count(const char *dir)
{
	const char *rest;
	int n = 0;
	for (int i = 0; i < g_count; i++)
		if (g_files[i].written && under(g_files[i].path, dir, &rest))
			n++;
	return n;
}

/* the n-th file under `dir` the machine wrote, in the order they were made */
const char *memfs_written(const char *dir, int n, const uint8_t **data, int64_t *size)
{
	const char *rest;
	for (int i = 0; i < g_count; i++)
		if (g_files[i].written && under(g_files[i].path, dir, &rest) && n-- == 0)
		{
			*data = g_files[i].data ? g_files[i].data : g_files[i].ro;
			*size = g_files[i].size;
			return rest;
		}
	return NULL;
}

/* ---- libretro-common's file layer ---------------------------------------- */

vfile *retro_vfs_file_open_impl(const char *path, unsigned mode, unsigned hints)
{
	(void)hints;
	if (path == NULL)
		return NULL;
	int i = find(path);
	if (i < 0 && !(mode & VFS_WRITE))
		return NULL;
	if (i >= 0 && is_dir(path))
		return NULL;
	if (i < 0)
		i = add(path);
	else if ((mode & VFS_WRITE) && !(mode & VFS_UPDATE_EXISTING))
	{
		g_files[i].size = 0; /* opened for writing: emptied */
		g_files[i].written = 1;
	}
	vfile *h = (vfile *)calloc(1, sizeof *h);
	h->file = i;
	h->mode = mode;
	normalize(path, h->path);
	if (mode & VFS_WRITE)
		g_files[i].written = 1;
	return h;
}

int retro_vfs_file_close_impl(vfile *h)
{
	free(h);
	return 0;
}

int retro_vfs_file_error_impl(vfile *h) { (void)h; return 0; }
int64_t retro_vfs_file_size_impl(vfile *h) { return h ? g_files[h->file].size : -1; }
int64_t retro_vfs_file_tell_impl(vfile *h) { return h ? h->pos : -1; }

int64_t retro_vfs_file_truncate_impl(vfile *h, int64_t length)
{
	if (h == NULL || length < 0)
		return -1;
	struct memfs_file *f = &g_files[h->file];
	if (length > f->size && own(f, length) == NULL)
		return -1;
	if (length > f->size)
		memset(f->data + f->size, 0, (size_t)(length - f->size));
	f->size = length;
	f->written = 1;
	return 0;
}

int64_t retro_vfs_file_seek_impl(vfile *h, int64_t offset, int whence)
{
	if (h == NULL)
		return -1;
	int64_t base = whence == 0 ? 0 : whence == 1 ? h->pos : g_files[h->file].size;
	if (base + offset < 0)
		return -1;
	h->pos = base + offset;
	return 0; /* as fseek, which upstream's own implementation returns */
}

int64_t retro_vfs_file_read_impl(vfile *h, void *s, uint64_t len)
{
	if (h == NULL || !(h->mode & VFS_READ))
		return -1;
	struct memfs_file *f = &g_files[h->file];
	if (h->pos >= f->size)
		return 0;
	int64_t n = f->size - h->pos;
	if ((uint64_t)n > len)
		n = (int64_t)len;
	memcpy(s, (f->data ? f->data : f->ro) + h->pos, (size_t)n);
	h->pos += n;
	return n;
}

int64_t retro_vfs_file_write_impl(vfile *h, const void *s, uint64_t len)
{
	if (h == NULL || !(h->mode & VFS_WRITE))
		return -1;
	struct memfs_file *f = &g_files[h->file];
	int64_t end = h->pos + (int64_t)len;
	if (own(f, end > f->size ? end : f->size) == NULL)
		return -1;
	if (h->pos > f->size)
		memset(f->data + f->size, 0, (size_t)(h->pos - f->size));
	memcpy(f->data + h->pos, s, (size_t)len);
	h->pos = end;
	if (end > f->size)
		f->size = end;
	f->written = 1;
	return (int64_t)len;
}

int retro_vfs_file_flush_impl(vfile *h) { (void)h; return 0; }

int retro_vfs_file_remove_impl(const char *path)
{
	int i = find(path);
	if (i < 0)
		return -1;
	/* the entry stays, nameless, so an open handle's index stays good */
	free(g_files[i].data);
	memset(&g_files[i], 0, sizeof g_files[i]);
	return 0;
}

int retro_vfs_file_rename_impl(const char *old_path, const char *new_path)
{
	int i = find(old_path);
	if (i < 0)
		return -1;
	int j = find(new_path);
	if (j >= 0 && j != i)
	{
		retro_vfs_file_remove_impl(new_path);
		i = find(old_path);
	}
	normalize(new_path, g_files[i].path);
	g_files[i].written = 1;
	return 0;
}

const char *retro_vfs_file_get_path_impl(vfile *h) { return h ? h->path : NULL; }

int retro_vfs_stat_64_impl(const char *path, int64_t *size)
{
	int i = path ? find(path) : -1;
	if (i >= 0)
	{
		if (size)
			*size = g_files[i].size;
		return VFS_STAT_VALID;
	}
	if (path && is_dir(path))
	{
		if (size)
			*size = 0;
		return VFS_STAT_VALID | VFS_STAT_DIR;
	}
	return 0;
}

int retro_vfs_stat_impl(const char *path, int32_t *size)
{
	int64_t s = 0;
	int r = retro_vfs_stat_64_impl(path, &s);
	if (size)
		*size = (int32_t)s;
	return r;
}

/* a directory exists while something is in it; making one is a no-op */
int retro_vfs_mkdir_impl(const char *dir) { (void)dir; return 0; }

static int by_name(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

vdir *retro_vfs_opendir_impl(const char *raw, bool include_hidden)
{
	(void)include_hidden;
	char dir[MEMFS_PATH];
	const char *rest;
	if (raw == NULL || !is_dir(raw))
		return NULL;
	normalize(raw, dir);
	vdir *d = (vdir *)calloc(1, sizeof *d);
	for (int i = 0; i < g_count && d->count < MEMFS_DIR_MAX; i++)
	{
		if (!under(g_files[i].path, dir, &rest))
			continue;
		char name[MEMFS_PATH];
		const char *slash = strchr(rest, '/');
		size_t n = slash ? (size_t)(slash - rest) : strlen(rest);
		memcpy(name, rest, n);
		name[n] = 0;
		int seen = 0;
		for (int k = 0; k < d->count; k++)
			if (same(d->names[k], name))
				seen = 1;
		if (seen)
			continue;
		strcpy(d->names[d->count], name);
		d->isdir[d->count] = slash != NULL;
		d->count++;
	}
	/* listed in name order, whatever order the files were made in */
	for (int a = 1; a < d->count; a++)
		for (int b = a; b > 0 && by_name(d->names[b - 1], d->names[b]) > 0; b--)
		{
			char t[MEMFS_PATH];
			char c = d->isdir[b];
			strcpy(t, d->names[b]);
			strcpy(d->names[b], d->names[b - 1]);
			strcpy(d->names[b - 1], t);
			d->isdir[b] = d->isdir[b - 1];
			d->isdir[b - 1] = c;
		}
	d->at = -1;
	return d;
}

bool retro_vfs_readdir_impl(vdir *d) { return d && ++d->at < d->count; }
const char *retro_vfs_dirent_get_name_impl(vdir *d) { return d && d->at >= 0 && d->at < d->count ? d->names[d->at] : NULL; }
bool retro_vfs_dirent_is_dir_impl(vdir *d) { return d && d->at >= 0 && d->at < d->count && d->isdir[d->at]; }
int retro_vfs_closedir_impl(vdir *d)
{
	free(d);
	return 0;
}
