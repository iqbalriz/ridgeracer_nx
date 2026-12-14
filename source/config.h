/* config.h -- Ridge Racer Slipstream's own constants (the runtime's settings
 * are in port_config.h).
 *
 * Ridge Racer Slipstream (com.namcobandaigames.ridgeracerss 2.3.7, versionCode
 * 2314, Namco Bandai / Invictus Games), armeabi-v7a. A NativeActivity:
 * libRidgeRacer.so is the game (Invictus' engine, GLES 2, Bullet, RakNet,
 * curl), with FMOD Ex (libfmodex.so, libfmodevent.so) for the sound and
 * libNMALib.so (Namco's ads) beside it. The data is the expansion file (OBB),
 * a "TLIBVER1" archive the engine reads itself. MIT.
 */
#ifndef RR_CONFIG_H
#define RR_CONFIG_H

#include "rt_settings.h"

#define RR_LIB_GAME    "libRidgeRacer.so"
#define RR_LIB_FMODEX  "libfmodex.so"
#define RR_LIB_FMODEV  "libfmodevent.so"
#define RR_LIB_NMA     "libNMALib.so"
#define RR_PACKAGE     PORT_PACKAGE
#define RR_VERSION_CODE 2314
#define RR_VERSION_NAME "2.3.7"

/* What Android gave the activity, at paths the runtime maps onto the SD card
 * (runtime/source/dcr_path.c): internal files -> <root>/data/files, external
 * files -> <root>/external/files, the OBB -> <root>/obb/<name>. */
#define RR_INTERNAL_DIR "/data/data/" RR_PACKAGE "/files"
#define RR_EXTERNAL_DIR "/storage/emulated/0/Android/data/" RR_PACKAGE "/files"
#define RR_OBB_NAME     "main.2314." RR_PACKAGE ".obb"
#define RR_OBB_PATH     "/storage/emulated/0/Android/obb/" RR_PACKAGE "/" RR_OBB_NAME

#endif /* RR_CONFIG_H */
