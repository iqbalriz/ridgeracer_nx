/* rr_obbio.c -- the OBB's one FILE, shared by every loading thread.
 *
 * CPackManager opens the OBB once; every CFile::Open / Read then does
 * fseek(shared, offset) + fread(shared) with no lock of its own. The engine
 * loads from more than one thread at a time, so one thread's seek lands
 * between another's seek and read: that read gets bytes from somewhere else
 * (files "not found", names full of garbage, libpng CRC errors, black car
 * textures). On a phone the gap between the two calls is tiny; on the SD card
 * it is not.
 *
 * Here the OBB's FILE keeps a read position per thread: fseek / ftell only
 * move this thread's position, and fread seeks to it and reads under one lock.
 * Every other FILE goes straight to the runtime's stdio.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "util.h"

void *b_fopen(const char *path, const char *mode);
int b_fclose(void *fp);
size_t b_fread(void *p, size_t sz, size_t n, void *fp);
int b_fseek(void *fp, long off, int whence);
long b_ftell(void *fp);

#define MAX_SHARED 4

static Mutex g_lock;
static void *volatile g_shared[MAX_SHARED]; /* the OBB FILEs open now */
static long g_size[MAX_SHARED];
static unsigned g_gen[MAX_SHARED]; /* bumped on each open, so old thread positions go stale */

static __thread struct {
  unsigned gen;
  long pos;
} t_pos[MAX_SHARED];

static int slot_of(void *fp) {
  if (!fp)
    return -1;
  for (int i = 0; i < MAX_SHARED; i++)
    if (g_shared[i] == fp)
      return i;
  return -1;
}

static long *my_pos(int i) {
  if (t_pos[i].gen != g_gen[i]) {
    t_pos[i].gen = g_gen[i];
    t_pos[i].pos = 0;
  }
  return &t_pos[i].pos;
}

static int is_obb(const char *path) {
  const size_t n = path ? strlen(path) : 0;
  return n > 4 && strcmp(path + n - 4, ".obb") == 0;
}

void *rr_fopen(const char *path, const char *mode) {
  void *fp = b_fopen(path, mode);
  if (!fp || !is_obb(path) || strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+'))
    return fp;
  mutexLock(&g_lock);
  for (int i = 0; i < MAX_SHARED; i++)
    if (!g_shared[i]) {
      b_fseek(fp, 0, SEEK_END);
      g_size[i] = b_ftell(fp);
      b_fseek(fp, 0, SEEK_SET);
      g_gen[i]++;
      g_shared[i] = fp;
      debugPrintf("[obb] %p: reads keep a position per thread (%ld bytes)\n", fp, g_size[i]);
      break;
    }
  mutexUnlock(&g_lock);
  return fp;
}

int rr_fclose(void *fp) {
  const int i = slot_of(fp);
  if (i >= 0) {
    mutexLock(&g_lock);
    g_shared[i] = NULL;
    mutexUnlock(&g_lock);
  }
  return b_fclose(fp);
}

int rr_fseek(void *fp, long off, int whence) {
  const int i = slot_of(fp);
  if (i < 0)
    return b_fseek(fp, off, whence);
  long *pos = my_pos(i);
  long to;
  switch (whence) {
  case SEEK_SET: to = off; break;
  case SEEK_CUR: to = *pos + off; break;
  case SEEK_END: to = g_size[i] + off; break;
  default: return -1;
  }
  if (to < 0)
    return -1;
  *pos = to;
  return 0;
}

long rr_ftell(void *fp) {
  const int i = slot_of(fp);
  return i < 0 ? b_ftell(fp) : *my_pos(i);
}

size_t rr_fread(void *p, size_t sz, size_t n, void *fp) {
  const int i = slot_of(fp);
  if (i < 0)
    return b_fread(p, sz, n, fp);
  long *pos = my_pos(i);
  mutexLock(&g_lock);
  size_t got = 0;
  if (b_fseek(fp, *pos, SEEK_SET) == 0)
    got = b_fread(p, sz, n, fp);
  mutexUnlock(&g_lock);
  *pos += (long)(got * sz);
  return got;
}
