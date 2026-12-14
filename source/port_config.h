/* port_config.h -- Ridge Racer Slipstream's settings for the android32
 * runtime.
 *
 * Macros only: the runtime's C files, its assembly and the NRO build read
 * this (runtime/source/rt_settings.h). What each setting does is next to its
 * default in the runtime; runtime/docs/ lists them all. MIT.
 */
#ifndef PORT_CONFIG_H
#define PORT_CONFIG_H

/* ------------------------------------------------------------------ the game */
#define PORT_TITLE    "Ridge Racer Slipstream"
#define PORT_NAME     "ridgeracer_nx"
#define PORT_PACKAGE  "com.namcobandaigames.ridgeracerss"
#define PORT_BANNER   "ridgeracer_nx: Ridge Racer Slipstream 2.3.7 (Invictus engine, NativeActivity, armeabi-v7a)"
/* libRidgeRacer.so is 10.7 MB on disk; the four modules together ~13 MB */
#define PORT_SO_REGION_BYTES (48u * 1024 * 1024)

/* The APK, by what is in it, whatever it is called (the OBB installer some
 * copies come with has no libRidgeRacer.so, so it is never picked). */
#define PORT_APK_DESC "Ridge Racer Slipstream (com.namcobandaigames.ridgeracerss, armeabi-v7a)"
#define PORT_APK_ROLES                                                                       \
  {.what = "the game",                                                                       \
   .need = (const char *const[]){"lib/armeabi-v7a/libRidgeRacer.so", NULL},                  \
   .flags = RT_APK_HIGHEST_VERSION}

/* ------------------------------------------------------------------ sound, input, frames */
/* FMOD Ex plays through OpenSL ES (it dlopens libOpenSLES.so). */
#define RT_OPENSLES           1
#define RT_BOOST_WATCH_THREAD 1  /* boost the long (loading) frames */
#define RT_PAD_MAX_PLAYERS    1  /* one player */
#define RT_PATH_TRACE_EXTRA   ".obb"

#endif
