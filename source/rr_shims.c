/* rr_shims.c -- the few libc and NDK imports of the game's modules that the
 * runtime has no shim for. MIT. */
#include <math.h>
#include <stdio.h>
#include <switch.h>

#include "bionic.h"
#include "util.h"


/* The putc() macro's flush: a FILE* from fopen() is newlib's, whose leading
 * BSD fields bionic's macro reads correctly (see b___srget). bionic's stdout
 * and stderr go to the log a character at a time. */
int b___swbuf(int c, void *fp) {
  unsigned char *p = fp;
  if (p >= b___sF && p < b___sF + 3 * B_FILE_SIZE) {
    static char line[256];
    static unsigned n;
    if (c == '\n' || n == sizeof line - 1) {
      line[n] = 0;
      debugPrintf("[stdout] %s\n", line);
      n = 0;
    } else
      line[n++] = (char)c;
    return c & 0xff;
  }
  return __swbuf_r(_REENT, c, (FILE *)fp);
}

/* bionic's FP_* values: NAN 1, INFINITE 2, ZERO 3, SUBNORMAL 4, NORMAL 5 */
int b___fpclassifyd(double d) {
  switch (fpclassify(d)) {
  case FP_NAN: return 1;
  case FP_INFINITE: return 2;
  case FP_ZERO: return 3;
  case FP_SUBNORMAL: return 4;
  default: return 5;
  }
}

unsigned b_alarm(unsigned secs) { (void)secs; return 0; }
int b_chown(const char *path, int uid, int gid) { (void)path, (void)uid, (void)gid; return 0; }
unsigned b_if_nametoindex(const char *name) { (void)name; return 0; }

/* RakNet's wake-up pair for its own sockets: no network here. */
int b_socketpair(int domain, int type, int proto, int sv[2]) {
  (void)domain, (void)type, (void)proto, (void)sv;
  b_set_errno(24 /* EMFILE */);
  return -1;
}

/* FLAG_KEEP_SCREEN_ON / FULLSCREEN: nothing to do on a console. */
void b_ANativeActivity_setWindowFlags(void *activity, uint32_t add, uint32_t remove) {
  (void)activity, (void)add, (void)remove;
}
