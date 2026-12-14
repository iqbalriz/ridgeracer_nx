/* rr_assets.c -- the game's APK assets: the NDK's AAssetManager over the zip.
 *
 * Ridge Racer Slipstream keeps almost everything in its expansion file (read
 * by the engine itself); from the APK it opens a few assets (fonts, the
 * downloader's pictures) with AAssetManager_open and AAsset_read / _seek /
 * _getBuffer. The other entry points are kept from the NativeActivity host
 * this file comes from: AAsset_openFileDescriptor (a descriptor and the range
 * of the APK that holds a stored entry) and AAssetManager_openDir. An AAsset
 * is only the entry's place in the zip until the engine asks for its bytes.
 *
 * The shims are named b_<symbol> (tools/gen_imports.py binds an import to the
 * b_ function of its name). MIT.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#ifndef MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#endif
#include <miniz/miniz.h>

#include "dcr_path.h"
#include "rr.h"
#include "util.h"

int b_open(const char *path, int lflags, ...);

/* ------------------------------------------------------------ the APK */
static mz_zip_archive g_zip;
static int g_zip_state; /* 0 not tried, 1 open, -1 failed */
static Mutex g_zip_lock;

static int zip_open(void) {
  if (g_zip_state)
    return g_zip_state > 0;
  memset(&g_zip, 0, sizeof g_zip);
  if (!mz_zip_reader_init_file(&g_zip, dcr_apk_path(), 0)) {
    debugPrintf("[assets] cannot open the APK %s\n", dcr_apk_path());
    g_zip_state = -1;
    return 0;
  }
  g_zip_state = 1;
  return 1;
}

/* "assets/<name>"; a leading "/" or "./" on name is dropped. */
static int entry_of(const char *name, char *out, size_t cap) {
  while (name[0] == '/' || (name[0] == '.' && name[1] == '/'))
    name += name[0] == '/' ? 1 : 2;
  if (snprintf(out, cap, "assets/%s", name) >= (int)cap)
    return -1;
  return 0;
}

/* A whole entry of the APK (e.g. "res/raw/test.mp4"), malloc'ed; NULL if it
 * is not there. */
uint8_t *rr_apk_read(const char *entry, size_t *len) {
  *len = 0;
  mutexLock(&g_zip_lock);
  uint8_t *p = zip_open() ? mz_zip_reader_extract_file_to_heap(&g_zip, entry, len, 0) : NULL;
  mutexUnlock(&g_zip_lock);
  return p;
}

/* -------------------------------------------------------------- NDK AAsset */
typedef struct {
  int index;
  size_t size;
  size_t pos;
  uint8_t *data;
} RrAsset;

static int g_mgr_tag;
static unsigned g_open_logged;

void *rr_asset_manager(void) { return &g_mgr_tag; }

void *b_AAssetManager_open(void *mgr, const char *filename, int mode) {
  (void)mgr, (void)mode;
  char entry[512];
  if (!filename || entry_of(filename, entry, sizeof entry))
    return NULL;
  mz_zip_archive_file_stat st;
  int idx = -1;
  mutexLock(&g_zip_lock);
  if (zip_open()) {
    idx = mz_zip_reader_locate_file(&g_zip, entry, NULL, 0);
    if (idx >= 0 && !mz_zip_reader_file_stat(&g_zip, (mz_uint)idx, &st))
      idx = -1;
  }
  mutexUnlock(&g_zip_lock);
  if (idx < 0) {
    if (g_open_logged++ < 32)
      debugPrintf("[assets] AAssetManager_open(%s): not in the APK\n", filename);
    return NULL;
  }
  RrAsset *a = calloc(1, sizeof *a);
  if (!a)
    return NULL;
  a->index = idx;
  a->size = (size_t)st.m_uncomp_size;
  return a;
}

void b_AAsset_close(void *asset) {
  RrAsset *a = asset;
  if (!a)
    return;
  if (a->data)
    mz_free(a->data);
  free(a);
}

/* off_t is 32 bits in bionic's armeabi-v7a */
int32_t b_AAsset_getLength(void *asset) { return asset ? (int32_t)((RrAsset *)asset)->size : 0; }

const void *b_AAsset_getBuffer(void *asset) {
  RrAsset *a = asset;
  if (!a)
    return NULL;
  if (!a->data) {
    size_t n = 0;
    mutexLock(&g_zip_lock);
    a->data = mz_zip_reader_extract_to_heap(&g_zip, (mz_uint)a->index, &n, 0);
    mutexUnlock(&g_zip_lock);
    if (!a->data)
      debugPrintf("[assets] entry %d could not be read\n", a->index);
  }
  return a->data;
}

/* Streamed reads: the whole entry inflated on the first read. */
int b_AAsset_read(void *asset, void *buf, size_t count) {
  RrAsset *a = asset;
  if (!a || !b_AAsset_getBuffer(a))
    return -1;
  const size_t left = a->size - a->pos, n = count < left ? count : left;
  memcpy(buf, a->data + a->pos, n);
  a->pos += n;
  return (int)n;
}

/* off_t is 32 bits */
int32_t b_AAsset_seek(void *asset, int32_t off, int whence) {
  RrAsset *a = asset;
  if (!a)
    return -1;
  const int64_t base = whence == 0 ? 0 : whence == 1 ? (int64_t)a->pos : (int64_t)a->size;
  const int64_t at = base + off;
  if (at < 0 || at > (int64_t)a->size)
    return -1;
  a->pos = (size_t)at;
  return (int32_t)at;
}

int32_t b_AAsset_getRemainingLength(void *asset) {
  RrAsset *a = asset;
  return a ? (int32_t)(a->size - a->pos) : 0;
}

/* The APK opened by itself, and the range of it that is the file. */
int b_AAsset_openFileDescriptor(void *asset, int32_t *start, int32_t *length) {
  RrAsset *a = asset;
  if (!a)
    return -1;
  mz_zip_archive_file_stat st;
  mutexLock(&g_zip_lock);
  const int ok = mz_zip_reader_file_stat(&g_zip, (mz_uint)a->index, &st);
  mutexUnlock(&g_zip_lock);
  if (!ok || st.m_method != 0) {
    debugPrintf("[assets] entry %d is compressed: no file descriptor for it\n", a->index);
    return -1;
  }
  FILE *f = fopen(dcr_apk_path(), "rb");
  uint8_t head[30];
  if (!f)
    return -1;
  const int got = fseek(f, (long)st.m_local_header_ofs, SEEK_SET) == 0 && fread(head, 1, sizeof head, f) == sizeof head;
  fclose(f);
  if (!got || memcmp(head, "PK\3\4", 4) != 0)
    return -1;
  const uint32_t name_len = head[26] | (uint32_t)head[27] << 8, extra_len = head[28] | (uint32_t)head[29] << 8;
  const int fd = b_open(dcr_apk_path(), 0 /* O_RDONLY */);
  if (fd < 0) {
    debugPrintf("[assets] the APK did not open as a descriptor\n");
    return -1;
  }
  if (start)
    *start = (int32_t)(st.m_local_header_ofs + sizeof head + name_len + extra_len);
  if (length)
    *length = (int32_t)st.m_uncomp_size;
  return fd;
}

/* ---------------------------------------------------- NDK AAssetDir */
typedef struct {
  char prefix[256];
  size_t prefix_len;
  mz_uint next;
  char name[256];
} RrAssetDir;

void *b_AAssetManager_openDir(void *mgr, const char *dirname) {
  (void)mgr;
  RrAssetDir *d = calloc(1, sizeof *d);
  if (!d)
    return NULL;
  char entry[256];
  if (!dirname || entry_of(dirname, entry, sizeof entry)) {
    free(d);
    return NULL;
  }
  size_t n = strlen(entry);
  while (n && entry[n - 1] == '/')
    entry[--n] = 0;
  snprintf(d->prefix, sizeof d->prefix, "%s/", entry);
  d->prefix_len = strlen(d->prefix);
  return d;
}

/* The files directly in the folder, as Android's list. */
const char *b_AAssetDir_getNextFileName(void *dir) {
  RrAssetDir *d = dir;
  if (!d)
    return NULL;
  const char *res = NULL;
  mutexLock(&g_zip_lock);
  if (zip_open()) {
    const mz_uint total = mz_zip_reader_get_num_files(&g_zip);
    char name[512];
    while (d->next < total && !res) {
      const mz_uint i = d->next++;
      if (mz_zip_reader_get_filename(&g_zip, i, name, sizeof name) == 0 || strncmp(name, d->prefix, d->prefix_len))
        continue;
      const char *rest = name + d->prefix_len;
      if (!*rest || strchr(rest, '/'))
        continue;
      snprintf(d->name, sizeof d->name, "%s", rest);
      res = d->name;
    }
  }
  mutexUnlock(&g_zip_lock);
  return res;
}

void b_AAssetDir_close(void *dir) { free(dir); }

/* ------------------------------------------------------------- libc shims */
/* bionic's fpos_t is a 32-bit off_t; gnustl's file streams keep it opaque. */
int b_fseek(void *fp, long off, int whence);
long b_ftell(void *fp);

int b_fgetpos(void *fp, int32_t *pos) {
  const long at = b_ftell(fp);
  if (at < 0)
    return -1;
  *pos = (int32_t)at;
  return 0;
}

int b_fsetpos(void *fp, const int32_t *pos) { return b_fseek(fp, *pos, 0 /* SEEK_SET */); }
