/* rr_main.c -- Ridge Racer Slipstream's part of the boot: the runtime's main()
 * (runtime/source/main.c) does the rest -- the log, config.ini, the APK found
 * by what it holds, its package checked -- and calls these.
 *
 * The first launch (runtime/source/dcr_setup.c, from the plan below): the four
 * libraries out of lib/armeabi-v7a/ and classes.txt (the Java class names its
 * classes.dex files define, which jni_core.c answers FindClass with), made
 * again whenever the APK changes (.setup stamps). The game's data is the
 * player's own expansion file in <root>/obb. The bar, in permille:
 *     0- 200  (the APK found and checked: the runtime's main())
 *   200- 800  the libraries unpacked (by bytes written)
 *   800- 950  the Java class list
 *        1000 the game starts
 * MIT.
 */
#include <stdio.h>

#include "config.h"
#include "dcr_path.h"
#include "dcr_setup.h"
#include "error.h"
#include "rr.h"
#include "rt_boot.h"
#include "util.h"

static const char *const k_libs[] = {RR_LIB_GAME, RR_LIB_FMODEX, RR_LIB_FMODEV, RR_LIB_NMA};

const RtSetupPlan port_setup_plan = {
    .libs = k_libs,
    .nlibs = 4,
    .libs_what = "Unpacking the game's libraries",
    .apk_requirement = "This port needs Ridge Racer Slipstream\n"
                       "(com.namcobandaigames.ridgeracerss, armeabi-v7a): the APK of your own copy.",
    .libs_p0 = 200,
    .libs_p1 = 800,
    .classes_p0 = 800,
    .classes_p1 = 950,
};

static void check_obb(void) {
  char real[DCR_PATH_MAX];
  dcr_translate_path(RR_OBB_PATH, real, sizeof real);
  FILE *f = fopen(real, "rb");
  if (!f)
    fatal_error("The game's data file is missing:\n%s\n\n"
                "Copy " RR_OBB_NAME "\n"
                "(the expansion file of your own copy, about 950 MB) into the\n"
                "obb folder in /switch/" PORT_NAME ".",
                real);
  fclose(f);
}

int port_load(const char *apk) {
  dcr_setup_from_apk(apk);
  check_obb();
  if (rr_load_engine() != 0)
    fatal_error("Could not load the game's libraries from %s.\n\n"
                "They are unpacked from the APK (lib/armeabi-v7a/) on launch: delete\n"
                "the .so files and .setup there to unpack them again. See debug.log.",
                dcr_game_root());
  return 0;
}

/* System.loadLibrary: the libraries' constructors; then the activity. */
void port_run(void) {
  rr_run_constructors();
  rr_game_run();
}

/* For the error screens. */
const char *port_apk_help(void) {
  return "Copy the APK of your own Ridge Racer Slipstream\n"
         "(com.namcobandaigames.ridgeracerss, armeabi-v7a) into /switch/" PORT_NAME ".\n"
         "Any file name ending in .apk works. The data file\n" RR_OBB_NAME "\n"
         "goes into /switch/" PORT_NAME "/obb.";
}
