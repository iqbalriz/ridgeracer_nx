/* rr_java.c -- the Java side of Ridge Racer Slipstream, as the engine sees it.
 *
 * The game's Java (RidgeRacerActivity, a NativeActivity, with Namco's
 * input, ads, store, Facebook and Google Play code) does not run here. The
 * engine calls it through the activity object ANativeActivity gives it:
 *   - device facts (GetUDID, GetDeviceName, GetVersionCode/Name, GetOrientation)
 *   - the expansion file's path (GetExpansionFileNameWithPath)
 *   - isOnline: false. The game's servers (news, offers, friends, online
 *     races) are gone; offline is what it is built to fall back to.
 *   - PlayIntroVideo: the Java plays res/raw/test.mp4 and then calls the
 *     native ContinueSplashUpdate. Here rr_video.c plays it and then
 *     ContinueSplashUpdate is called on the main loop's next turn
 *     (rr_java_pump).
 *   - the controller, through RRSSAndroidNwInputControllerDelegate
 *     (rr_input.c).
 *   - ShowInputTextDialog: the Switch's keyboard (the player's name).
 *   - pop-ups, store, ads, Facebook, Google Play, notifications: logged and
 *     ignored.
 * Anything else the engine asks for is logged once as unhandled (jni_core.c):
 * that list is the to-do list. MIT.
 */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "jni.h"
#include "rr.h"
#include "util.h"

#define ACT "com/namcobandaigames/ridgeracerss/RidgeRacerActivity"
#define DEL "com/namcobandaigames/ridgeracerss/RRSSAndroidNwInputControllerDelegate"
#define S "Ljava/lang/String;"

#define H(fn) static jvalue fn(JObj *self, const jvalue *a, const JMethod *m)

JObj *g_activity;

/* Work the Java would do later on the UI thread, done on the main loop. */
static volatile int g_continue_splash, g_obb_state = -1;
static Mutex g_text_lock;
static int g_text_pending, g_text_max;
static char g_text_title[128], g_text_initial[128];

/* ShowInputTextDialog: an AlertDialog with an EditText; Ok hands the text to
 * the native InputTextChanged(String), Cancel does nothing. Here the
 * Switch's keyboard, on the main thread (the game thread keeps drawing). */
static void text_dialog(void) {
  char title[128], initial[128], out[256];
  int max;
  mutexLock(&g_text_lock);
  if (!g_text_pending) {
    mutexUnlock(&g_text_lock);
    return;
  }
  g_text_pending = 0;
  memcpy(title, g_text_title, sizeof title);
  memcpy(initial, g_text_initial, sizeof initial);
  max = g_text_max;
  mutexUnlock(&g_text_lock);

  SwkbdConfig kbd;
  if (R_FAILED(swkbdCreate(&kbd, 0))) {
    debugPrintf("[java] no software keyboard\n");
    return;
  }
  swkbdConfigMakePresetDefault(&kbd);
  swkbdConfigSetHeaderText(&kbd, title);
  swkbdConfigSetInitialText(&kbd, initial);
  swkbdConfigSetStringLenMax(&kbd, max > 0 && max < 64 ? (u32)max : 64);
  out[0] = 0;
  const Result rc = swkbdShow(&kbd, out, sizeof out);
  swkbdClose(&kbd);
  if (R_FAILED(rc)) {
    debugPrintf("[java] keyboard cancelled (0x%x)\n", rc);
    return;
  }
  debugPrintf("[java] keyboard: \"%s\"\n", out);
  rr_call_native_l("InputTextChanged", jni_str(out));
}

void rr_java_pump(void) {
  text_dialog();
  if (g_continue_splash) {
    g_continue_splash = 0;
    rr_call_native("ContinueSplashUpdate");
  }
  if (g_obb_state >= 0) {
    const int st = g_obb_state;
    g_obb_state = -1;
    rr_call_native_i("handleDownloadStateChanged", st);
  }
}

/* ClassLoader.loadClass("a.b.C") */
H(h_getClassLoader) { return jv_l(jni_singleton("java/lang/ClassLoader")); }

H(h_loadClass) {
  char name[112];
  snprintf(name, sizeof name, "%s", jni_utf(a[0].l));
  for (char *p = name; *p; p++)
    if (*p == '.')
      *p = '/';
  return jv_l(jni_class(name)->obj);
}

/* ----------------------------------------------------- RidgeRacerActivity */
H(h_GetExpansionFileNameWithPath) {
  debugPrintf("[java] GetExpansionFileNameWithPath(main=%d) -> " RR_OBB_PATH "\n", a[0].z);
  return jv_l(jni_str(RR_OBB_PATH));
}

H(h_GetUDID) { return jv_l(jni_str("3500000000000000000000000000000000000000")); }
H(h_GetDeviceName) { return jv_l(jni_str("Nintendo Switch")); }
H(h_GetVersionCode) { return jv_i(RR_VERSION_CODE); }
H(h_GetVersionName) { return jv_l(jni_str(RR_VERSION_NAME)); }
H(h_getExternalDataPath) { return jv_l(jni_str(RR_EXTERNAL_DIR)); }
H(h_getAppPackageName) { return jv_l(jni_str(RR_PACKAGE)); }

void rr_java_continue(void) { g_continue_splash = 1; }

/* The VideoView plays res/raw/test.mp4; rr_video.c does here, then calls
 * rr_java_continue. */
H(h_PlayIntroVideo) {
  rr_video_request("test.mp4");
  return jv_none();
}

/* The downloader's STATE_COMPLETED: the file is there. */
H(h_ExpansionDownload) {
  debugPrintf("[java] %s: the expansion file is already there\n", m->name);
  g_obb_state = 5;
  return jv_none();
}

H(h_ShowInputTextDialog) {
  mutexLock(&g_text_lock);
  snprintf(g_text_title, sizeof g_text_title, "%s", jni_utf(a[0].l));
  snprintf(g_text_initial, sizeof g_text_initial, "%s", jni_utf(a[1].l));
  g_text_max = a[2].i;
  g_text_pending = 1;
  mutexUnlock(&g_text_lock);
  debugPrintf("[java] ShowInputTextDialog(\"%s\", \"%s\", %d)\n", g_text_title, g_text_initial, g_text_max);
  return jv_none();
}

H(h_logged) {
  debugPrintf("[java] %s%s\n", m->name, m->sig);
  return jv_none();
}

H(h_ShowInfoBox) {
  debugPrintf("[java] ShowInfoBox(%d, \"%s\", \"%s\", %d)\n", a[0].i, jni_utf(a[1].l), jni_utf(a[2].l), a[3].z);
  return jv_none();
}

/* ------------------------------------- RRSSAndroidNwInputControllerDelegate */
H(h_delegate_instance) { return jv_l(jni_singleton(DEL)); }
/* getState(STATE_CONNECTION, which CController passes as 1): connected. Always: a Switch has a
 * controller (Joy-Cons attached or not, the getters read what is there), and
 * CController reads the buttons only while it is connected. */
H(h_delegate_getState) { return jv_i(a[0].i == 1); }
H(h_delegate_isConnected) { return jv_z(1); }
H(h_delegate_getKeyCode) { return jv_i(rr_pad_key(a[0].i)); }
H(h_delegate_getAxisValue) { return jv_f(rr_pad_axis(a[0].i)); }

const JMethodDef jni_method_defs[] = {
    {"android/app/NativeActivity", "getClassLoader", NULL, h_getClassLoader},
    {"android/content/Context", "getClassLoader", NULL, h_getClassLoader},
    {"java/lang/Class", "getClassLoader", NULL, h_getClassLoader},
    {"java/lang/ClassLoader", "loadClass", NULL, h_loadClass},

    {ACT, "getClassLoader", NULL, h_getClassLoader},
    {ACT, "GetExpansionFileNameWithPath", "(Z)" S, h_GetExpansionFileNameWithPath},
    {ACT, "GetUDID", "()" S, h_GetUDID},
    {ACT, "GetDeviceName", "()" S, h_GetDeviceName},
    {ACT, "GetVersionCode", "()I", h_GetVersionCode},
    {ACT, "GetVersionName", "()" S, h_GetVersionName},
    {ACT, "GetOrientation", "()I", jni_h_zero},
    {ACT, "getExternalDataPath", "()" S, h_getExternalDataPath},
    {ACT, "getAppPackageName", "()" S, h_getAppPackageName},
    {ACT, "isOnline", "()Z", jni_h_false},
    {ACT, "PlayIntroVideo", "()V", h_PlayIntroVideo},
    {ACT, "ExpansionDownload", "()V", h_ExpansionDownload},
    {ACT, "expansionDownload", "()V", h_ExpansionDownload},
    {ACT, "ShowInfoBox", NULL, h_ShowInfoBox},
    {ACT, "ShowInputTextDialog", "(" S S "I)V", h_ShowInputTextDialog},
    {ACT, "HideInfoBox", NULL, h_logged},
    /* store, ads, Facebook, Google Play, notifications, analytics */
    {ACT, NULL, NULL, h_logged},

    {DEL, "getInstance", NULL, h_delegate_instance},
    {DEL, "getState", "(I)I", h_delegate_getState},
    {DEL, "isConnected", "()Z", h_delegate_isConnected},
    {DEL, "getKeyCode", "(I)I", h_delegate_getKeyCode},
    {DEL, "getAxisValue", "(I)F", h_delegate_getAxisValue},
    {DEL, "init", "()Z", jni_h_true}, /* CController enables polling on it */
    {DEL, "getInfo", "(I)I", jni_h_zero},
    {DEL, NULL, NULL, jni_h_void},
    {NULL, NULL, NULL, NULL},
};

const JFieldDef jni_field_defs[] = {
    {NULL, NULL, NULL, 0, NULL},
};

const char *const jni_class_supers[][2] = {
    {ACT, "android/app/NativeActivity"},
    {"android/app/NativeActivity", "android/app/Activity"},
    {"android/app/Activity", "android/content/Context"},
    {NULL, NULL},
};

const char *const jni_missing_classes[] = {
    NULL,
};

void rr_java_init(void) {
  jni_init();
  g_activity = jni_singleton(ACT);
  debugPrintf("[java] RidgeRacerActivity %p\n", (void *)g_activity);
}
