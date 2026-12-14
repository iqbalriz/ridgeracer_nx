/* rr_activity.c -- plays the part of Android's NativeActivity.
 *
 * The game is a NativeActivity built on native_app_glue. Android loads the
 * library, calls ANativeActivity_onCreate on the UI thread and then, on the
 * same thread, the callbacks the glue put into activity->callbacks, one per
 * event of the activity's life. The glue turns each into a message down a pipe
 * to android_main, which runs on a thread of its own: it makes its EGL context
 * there and draws there. This file does what Android does, in Android's order;
 * the main thread is the UI thread (it also reads the pad, rr_input.c).
 *
 *   onCreate, onStart, onResume, onNativeWindowCreated, onInputQueueCreated,
 *   onWindowFocusChanged(1), then at the end onWindowFocusChanged(0), onPause,
 *   onInputQueueDestroyed, onNativeWindowDestroyed, onStop, onDestroy.
 *
 * ANativeActivity's layout is the NDK's: the engine reads it directly
 * (activity->assetManager at +32). MIT.
 */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_boost.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "gl_layer.h"
#include "jni.h"
#include "bionic_pthread.h"
#include "rr.h"
#include "rt_audout.h"
#include "rt_applet.h"
#include "rt_window.h"
#include "util.h"
#include "watchdog.h"

void *rr_asset_manager(void);
void *b_ANativeWindow_fromSurface(void *env, void *surface);

typedef struct {
  void (*onStart)(void *);
  void (*onResume)(void *);
  void *(*onSaveInstanceState)(void *, size_t *);
  void (*onPause)(void *);
  void (*onStop)(void *);
  void (*onDestroy)(void *);
  void (*onWindowFocusChanged)(void *, int);
  void (*onNativeWindowCreated)(void *, void *);
  void (*onNativeWindowResized)(void *, void *);
  void (*onNativeWindowRedrawNeeded)(void *, void *);
  void (*onNativeWindowDestroyed)(void *, void *);
  void (*onInputQueueCreated)(void *, void *);
  void (*onInputQueueDestroyed)(void *, void *);
  void (*onContentRectChanged)(void *, const void *);
  void (*onConfigurationChanged)(void *);
  void (*onLowMemory)(void *);
} NativeCallbacks;

typedef struct {
  NativeCallbacks *callbacks;
  void *vm;
  void *env;
  void *clazz;
  const char *internalDataPath;
  const char *externalDataPath;
  int32_t sdkVersion;
  void *instance;
  void *assetManager;
  const char *obbPath;
} NativeActivity;

static NativeCallbacks g_callbacks;
static NativeActivity g_na;
static volatile int g_finish;
static int g_up;

/* ANativeActivity_finish: the game's own quit */
void b_ANativeActivity_finish(void *activity) {
  (void)activity;
  debugPrintf("[game] ANativeActivity_finish\n");
  g_finish = 1;
}

/* Not in the runtime's EGL layer: the real one. */
unsigned b_eglBindAPI(unsigned api) {
  unsigned (*bind_api)(unsigned) = (unsigned (*)(unsigned))dcr_gl_lookup("eglBindAPI");
  return bind_api ? bind_api(api) : 1;
}

/* For the watchdog: frames presented. */
uint64_t dcr_boot_frames(void) { return dcr_gl_frames(); }

/* --------------------------------------------------------- lifecycle */
/* The runtime's applet lifecycle (rt_applet.c) calls these from the main
 * thread's rt_applet_poll(). */
void port_focus_lost(void) {
  if (!g_up)
    return;
  g_callbacks.onWindowFocusChanged(&g_na, 0);
  g_callbacks.onPause(&g_na);
}

void port_focus_gained(void) {
  if (!g_up)
    return;
  g_callbacks.onResume(&g_na);
  g_callbacks.onWindowFocusChanged(&g_na, 1);
}

/* HOME and sleep freeze the whole process; the runtime's clocks find each
 * freeze: what Android does around it, onPause then onResume. */
void port_process_frozen(unsigned count) {
  debugPrintf("[game] the process was held (HOME menu or sleep; freeze %u)\n", count);
  port_focus_lost();
  port_focus_gained();
}

static void ensure_dir(const char *android_path) {
  char real[DCR_PATH_MAX];
  rt_mkdirs(dcr_translate_path(android_path, real, sizeof real));
}

/* ----------------------------------------------------------------- run */
/* Back to the loader with the game's threads (the engine, FMOD's mixer and
 * streamer, the downloader) still running in code that is about to go froze
 * the console. The sound stops first (the OpenSL thread lets audout go),
 * then every thread of the game is paused for good. */
void dcr_audio_close(void); /* opensles.c */

static void pause_one(BThread *t, void *self) {
  if (t != self && t->handle != INVALID_HANDLE && !t->finished)
    svcSetThreadActivity(t->handle, ThreadActivity_Paused);
}

static void stop_game_threads(void) {
  dcr_audio_close();
  svcSleepThread(100000000ll); /* the sound thread's last submit */
  b_pause_lock();
  b_thread_foreach(pause_one, b_thread_self());
  b_pause_unlock();
  rt_audout_close();
  debugPrintf("[game] the game's threads are stopped\n");
}

int rr_game_run(void) {
  rr_java_init();
  ensure_dir(RR_INTERNAL_DIR);
  ensure_dir(RR_EXTERNAL_DIR);

  g_na.callbacks = &g_callbacks;
  g_na.vm = g_jni_vm;
  g_na.env = g_jni_env;
  g_na.clazz = g_activity;
  g_na.internalDataPath = RR_INTERNAL_DIR;
  g_na.externalDataPath = RR_EXTERNAL_DIR;
  g_na.sdkVersion = 28;
  g_na.assetManager = rr_asset_manager();
  g_na.obbPath = "/storage/emulated/0/Android/obb/" RR_PACKAGE;

  rr_input_init();
  void *window = b_ANativeWindow_fromSurface(g_jni_env, NULL);

  debugPrintf("[game] ANativeActivity_onCreate()\n");
  rr_entry()(&g_na, NULL, 0);
  /* RidgeRacerActivity.onCreate, after NativeActivity's: */
  rr_call_native("nativeInitGlobals");
  rr_call_native("nativeResumeOBBDownload");
  g_callbacks.onStart(&g_na);
  g_callbacks.onResume(&g_na);
  g_callbacks.onNativeWindowCreated(&g_na, window);
  g_callbacks.onInputQueueCreated(&g_na, rr_input_queue());
  g_callbacks.onWindowFocusChanged(&g_na, 1);
  g_up = 1;
  debugPrintf("[game] the activity is up\n");
  log_flush_ring();

  dcr_watchdog_start();

  u64 last_report = armGetSystemTick();
  unsigned long last_frames = 0;
  int first = 1, quiet = 0;
  while (!g_finish && !rt_exit_requested() && appletMainLoop()) {
    rt_applet_poll(); /* focus, freezes: port_focus_lost/gained, port_process_frozen */
    if (rt_focused())
      rr_input_poll();
    rr_java_pump();
    svcSleepThread(8000000ll);

    const unsigned long frames = (unsigned long)dcr_gl_frames();
    if (first && frames) {
      first = 0;
      dcr_boost_launch_end();
      debugPrintf("[game] first frame presented\n");
    }
    /* From ~3 s after the first picture the log goes to a RAM ring (util.c),
     * written out every 10 s and by the watchdog. */
    if (!quiet && frames >= 180) {
      quiet = 1;
      log_set_quiet(1);
    }
    const u64 now = armGetSystemTick();
    if (armTicksToNs(now - last_report) >= 10000000000ull) {
      const double secs = (double)armTicksToNs(now - last_report) / 1e9;
      debugPrintf("[game] %lu frames (%.1f fps), %d Java objects\n", frames, (double)(frames - last_frames) / secs,
                  jni_live_objects());
      dcr_boost_report();
      last_report = now;
      last_frames = frames;
      log_flush_ring();
    }
  }

  debugPrintf("[game] leaving (%s)\n", g_finish ? "the game quit" : "closed from the system");
  log_set_quiet(0);
  rt_applet_stop();
  /* The engine saves as it goes; the process ends here without its teardown,
   * which waits on threads and contexts that are about to go anyway. */
  g_up = 0;
  stop_game_threads();
  debugPrintf("[game] closed\n");
  log_flush_ring();
  return 0;
}
