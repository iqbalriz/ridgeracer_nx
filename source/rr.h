/* rr.h -- the Ridge Racer Slipstream side of the port: the pieces that stand
 * in for Android's NativeActivity and for the game's Java
 * (RidgeRacerActivity), talking to each other. MIT. */
#ifndef RR_H
#define RR_H
#include <stddef.h>
#include <stdint.h>

#include "jni.h"

/* ------------------------------------------------------------ the engine */
/* native_app_glue's ANativeActivity_onCreate, which starts android_main on
 * its own thread. */
typedef void (*RrOnCreate)(void *activity, void *saved_state, size_t saved_size);

int rr_load_engine(void);     /* load, relocate, resolve, map; 0 on success */
RrOnCreate rr_entry(void);
void rr_run_constructors(void);
void rr_call_native(const char *name);              /* a RidgeRacerActivity native, ()V */
void rr_call_native_i(const char *name, int value); /* one of (I)V */
void rr_call_native_l(const char *name, void *obj);  /* one of (Ljava/...;)V */

/* ---------------------------------------------------------- the Java side */
extern JObj *g_activity;      /* com.namcobandaigames.ridgeracerss.RidgeRacerActivity */
void rr_java_init(void);
void rr_java_pump(void); /* main loop: calls the Java would make later */
void rr_java_continue(void); /* the intro movie is over: ContinueSplashUpdate */

/* ------------------------------------------------------------ the movie */
void rr_video_request(const char *name); /* res/raw/<name>, at the next swap */
int rr_video_pending(void);
int rr_video_begin(void);
int rr_video_active(void);
void rr_video_skip(void);
void rr_video_draw(void);
void rr_video_end(void);
uint8_t *rr_apk_read(const char *entry, size_t *len); /* rr_assets.c */

/* ------------------------------------------------------------ the activity */
int rr_game_run(void);

/* ---------------------------------------------------------------- input */
void *rr_input_queue(void);
void rr_input_init(void);
void rr_input_poll(void);
int rr_pad_key(int android_key_code); /* 1 while held */
float rr_pad_axis(int android_axis);
void rr_input_swallow_held(void); /* held buttons unseen until let go */
void rr_input_block(int on);       /* no buttons for the game while on */

#endif /* RR_H */
