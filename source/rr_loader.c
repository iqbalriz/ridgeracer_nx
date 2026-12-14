/* rr_loader.c -- loading Ridge Racer Slipstream's modules.
 *
 * Four of the APK's lib/armeabi-v7a libraries are loaded, in the order
 * Android's linker would bring them in: libfmodex.so, libfmodevent.so (which
 * needs libfmodex), libNMALib.so, then libRidgeRacer.so (which needs all
 * three). They import from each other, so every module is loaded and
 * relocated first, then each resolved (so_resolve looks in the other loaded
 * modules after the shims), then all mapped as code. libImmEndpointWarpJ.so
 * and the Crashlytics pair are only used from Java and are not loaded. MIT.
 */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "config.h"
#include "dcr_path.h"
#include "error.h"
#include "imports.h"
#include "jni.h"
#include "rr.h"
#include "so_util.h"
#include "util.h"

static const char *const k_order[] = {RR_LIB_FMODEX, RR_LIB_FMODEV, RR_LIB_NMA, RR_LIB_GAME};
#define NMODS (sizeof k_order / sizeof k_order[0])
void rr_apply_patches(so_module *game); /* rr_patches.c */

static so_module g_mods[NMODS];
static so_module *const g_game = &g_mods[NMODS - 1];
static RrOnCreate g_on_create;

RrOnCreate rr_entry(void) { return g_on_create; }

int rr_load_engine(void) {
  for (unsigned i = 0; i < NMODS; i++) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dcr_game_root(), k_order[i]);
    const int rc = so_load(&g_mods[i], path, NULL, PORT_SO_REGION_BYTES);
    if (rc < 0) {
      const char *why = rc == -1 ? "cannot open it, or it is not a 32-bit ARM ELF"
                      : rc == -2 ? "out of memory"
                      : rc == -3 ? "larger than PORT_SO_REGION_BYTES"
                      : rc == -4 ? "too many program headers" : "?";
      debugPrintf("[boot] so_load(%s) failed rc=%d: %s\n", path, rc, why);
      return -1;
    }
    so_relocate(&g_mods[i]);
  }
  for (unsigned i = 0; i < NMODS; i++) {
    const int missing = so_resolve(&g_mods[i], dcr_imports, dcr_imports_count, 1);
    debugPrintf("[boot] %s %u KB  staged %p -> %p  (%d unresolved imports)\n", g_mods[i].base_name,
                (unsigned)(g_mods[i].load_size >> 10), g_mods[i].load_base, g_mods[i].load_virtbase, missing);
    /* libgcc's __sync_* on ARM Linux call the kernel's user helpers through
     * literal pools: point any at the runtime's kuser.S. */
    so_fix_kuser_helpers(&g_mods[i]);
  }
  for (unsigned i = 0; i < NMODS; i++) {
    so_finalize(&g_mods[i]);
    so_flush_caches(&g_mods[i]);
  }
  g_on_create = (RrOnCreate)so_try_find_addr_rx(g_game, "ANativeActivity_onCreate");
  if (!g_on_create) {
    debugPrintf("[boot] %s has no ANativeActivity_onCreate: not the game this port knows\n", RR_LIB_GAME);
    return -2;
  }
  debugPrintf("[boot] engine mapped at %p\n", g_game->load_virtbase);
  rr_apply_patches(g_game);
  return 0;
}

/* System.loadLibrary, module by module: the constructors, then JNI_OnLoad
 * where there is one (libNMALib and libRidgeRacer keep the VM from it). */
void rr_run_constructors(void) {
  for (unsigned i = 0; i < NMODS; i++) {
    so_execute_init_array(&g_mods[i]);
    int (*on_load)(void *, void *) = (int (*)(void *, void *))so_try_find_addr_rx(&g_mods[i], "JNI_OnLoad");
    if (on_load) {
      const int v = on_load(g_jni_vm, NULL);
      debugPrintf("[boot] %s JNI_OnLoad -> 0x%x\n", k_order[i], v);
    }
  }
  debugPrintf("[boot] constructors done\n");
}

/* RidgeRacerActivity's native methods that take nothing: (JNIEnv*, jobject). */
void rr_call_native(const char *name) {
  char sym[160];
  snprintf(sym, sizeof sym, "Java_com_namcobandaigames_ridgeracerss_RidgeRacerActivity_%s", name);
  void (*fn)(void *, void *) = (void (*)(void *, void *))so_try_find_addr_rx(g_game, sym);
  if (!fn) {
    debugPrintf("[java] no native %s\n", name);
    return;
  }
  debugPrintf("[java] -> %s()\n", name);
  fn(g_jni_env, g_activity);
  debugPrintf("[java] <- %s()\n", name);
}

void rr_call_native_i(const char *name, int value) {
  char sym[160];
  snprintf(sym, sizeof sym, "Java_com_namcobandaigames_ridgeracerss_RidgeRacerActivity_%s", name);
  void (*fn)(void *, void *, int) = (void (*)(void *, void *, int))so_try_find_addr_rx(g_game, sym);
  if (!fn) {
    debugPrintf("[java] no native %s\n", name);
    return;
  }
  debugPrintf("[java] -> %s(%d)\n", name, value);
  fn(g_jni_env, g_activity, value);
}

void rr_call_native_l(const char *name, void *obj) {
  char sym[160];
  snprintf(sym, sizeof sym, "Java_com_namcobandaigames_ridgeracerss_RidgeRacerActivity_%s", name);
  void (*fn)(void *, void *, void *) = (void (*)(void *, void *, void *))so_try_find_addr_rx(g_game, sym);
  if (!fn) {
    debugPrintf("[java] no native %s\n", name);
    return;
  }
  debugPrintf("[java] -> %s(obj)\n", name);
  fn(g_jni_env, g_activity, obj);
}
