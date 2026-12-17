/* rr_input.c -- the AInputQueue, and the Switch's input as Android events.
 *
 * native_app_glue attaches the queue to android_main's looper and, when the
 * looper says it is readable, takes every event with AInputQueue_getEvent and
 * hands it to the engine's onInputEvent (android_main). The queue here is a
 * ring of events made on the main thread, with a pipe alongside it holding one
 * byte per event for the looper to watch.
 *
 * Ridge Racer Slipstream takes only two things from this queue (its
 * onInputEvent, disassembled): the touch screen (source 0x1002, the usual
 * DOWN / POINTER_DOWN / MOVE / POINTER_UP / UP actions) and the BACK key (4),
 * on its release. The controller is read another way: see "the pad" below.
 * MIT.
 */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <switch.h>

#include "dcr_config.h"
#include "imports.h"
#include "rr.h"
#include "rt_pad.h"
#include "rt_window.h"
#include "util.h"

int b_pipe(int fds[2]);
int b_ALooper_addFd(void *l, int fd, int ident, int events, void *cb, void *data);
int b_ALooper_removeFd(void *l, int fd);
long b_read(int fd, void *buf, size_t n);
long b_write(int fd, const void *buf, size_t n);

/* ------------------------------------------------------------- the events */
#define AINPUT_EVENT_TYPE_KEY 1
#define AINPUT_EVENT_TYPE_MOTION 2
#define SRC_TOUCH 0x1002
#define ACT_DOWN 0
#define ACT_UP 1
#define ACT_MOVE 2
#define ACT_POINTER_DOWN 5
#define ACT_POINTER_UP 6
#define MAX_POINTERS 10
#define AXIS_COUNT 20

/* Begins as the runtime's RtInputEvent, whose getters (android_ndk.c) read the
 * type, device, action, key code and meta state of it. */
typedef struct {
  int32_t type, device_id, action, key_code, meta_state;
  int32_t source;
  int32_t count;
  int32_t id[MAX_POINTERS];
  float x[MAX_POINTERS], y[MAX_POINTERS];
  float axis[AXIS_COUNT];
} RrEvent;

#define RING 256
static struct {
  Mutex lock;
  RrEvent *ev[RING];
  unsigned head, tail;
  int rfd, wfd;
  void *looper;
} g_q;

void *rr_input_queue(void) { return &g_q; }

static void q_push(RrEvent *e) {
  mutexLock(&g_q.lock);
  if (g_q.head - g_q.tail >= RING) { /* the game has stopped reading */
    mutexUnlock(&g_q.lock);
    free(e);
    return;
  }
  g_q.ev[g_q.head++ % RING] = e;
  mutexUnlock(&g_q.lock);
  const char b = 1;
  b_write(g_q.wfd, &b, 1);
}

void b_AInputQueue_attachLooper(void *q, void *looper, int ident, void *cb, void *data) {
  (void)q;
  g_q.looper = looper;
  b_ALooper_addFd(looper, g_q.rfd, ident, 1 /* ALOOPER_EVENT_INPUT */, cb, data);
}

void b_AInputQueue_detachLooper(void *q) {
  (void)q;
  if (g_q.looper)
    b_ALooper_removeFd(g_q.looper, g_q.rfd);
  g_q.looper = NULL;
}

int32_t b_AInputQueue_getEvent(void *q, void **out) {
  (void)q;
  RrEvent *e = NULL;
  mutexLock(&g_q.lock);
  if (g_q.tail != g_q.head)
    e = g_q.ev[g_q.tail++ % RING];
  mutexUnlock(&g_q.lock);
  if (!e)
    return -1;
  char b;
  b_read(g_q.rfd, &b, 1);
  *out = e;
  return 0;
}

int32_t b_AInputQueue_preDispatchEvent(void *q, void *ev) {
  (void)q, (void)ev;
  return 0;
}

void b_AInputQueue_finishEvent(void *q, void *ev, int handled) {
  (void)q, (void)handled;
  free(ev);
}

/* The getters the runtime does not have. */
int32_t b_AInputEvent_getSource(const RrEvent *e) { return e->source; }
int32_t b_AKeyEvent_getFlags(const RrEvent *e) { (void)e; return 0; }
int32_t b_AMotionEvent_getFlags(const RrEvent *e) { (void)e; return 0; }
int32_t b_AMotionEvent_getMetaState(const RrEvent *e) { (void)e; return 0; }
int32_t b_AMotionEvent_getAction(const RrEvent *e) { return e->action; }
size_t b_AMotionEvent_getPointerCount(const RrEvent *e) { return (size_t)e->count; }
int32_t b_AMotionEvent_getPointerId(const RrEvent *e, size_t i) { return e->id[i]; }
size_t b_AMotionEvent_getHistorySize(const RrEvent *e) { (void)e; return 0; }
float b_AMotionEvent_getX(const RrEvent *e, size_t i) { return e->x[i]; }
float b_AMotionEvent_getY(const RrEvent *e, size_t i) { return e->y[i]; }
float b_AMotionEvent_getHistoricalX(const RrEvent *e, size_t i, size_t h) { (void)h; return e->x[i]; }
float b_AMotionEvent_getHistoricalY(const RrEvent *e, size_t i, size_t h) { (void)h; return e->y[i]; }


/* ---------------------------------------------------------- the fingers */
/* The fingers down now, by Android's pointer id */
static struct {
  int on;
  float x, y;
} g_ptr[MAX_POINTERS];

static RrEvent *touch_event(int action) {
  RrEvent *e = calloc(1, sizeof *e);
  if (!e)
    return NULL;
  e->type = AINPUT_EVENT_TYPE_MOTION;
  e->source = SRC_TOUCH;
  e->action = action;
  for (int k = 0; k < MAX_POINTERS; k++)
    if (g_ptr[k].on) {
      e->id[e->count] = k;
      e->x[e->count] = g_ptr[k].x;
      e->y[e->count] = g_ptr[k].y;
      e->count++;
    }
  return e;
}

static int finger_index(int id) {
  int idx = 0;
  for (int k = 0; k < id; k++)
    idx += g_ptr[k].on;
  return idx;
}

static int fingers_down(void) {
  int n = 0;
  for (int k = 0; k < MAX_POINTERS; k++)
    n += g_ptr[k].on;
  return n;
}

static void finger_down(int id, float x, float y) {
  g_ptr[id].on = 1, g_ptr[id].x = x, g_ptr[id].y = y;
  const int n = fingers_down();
  RrEvent *e = touch_event(n == 1 ? ACT_DOWN : ACT_POINTER_DOWN | finger_index(id) << 8);
  if (e)
    q_push(e);
  if (dcr_config()->log_input)
    debugPrintf("[input] finger %d down at %.0f,%.0f\n", id, x, y);
}

static void finger_up(int id) {
  const int n = fingers_down();
  RrEvent *e = touch_event(n == 1 ? ACT_UP : ACT_POINTER_UP | finger_index(id) << 8);
  if (e)
    q_push(e);
  g_ptr[id].on = 0;
  if (dcr_config()->log_input)
    debugPrintf("[input] finger %d up\n", id);
}

/* HidTouchScreenState -> fingers, the 1280x720 touch screen on the window */
static struct {
  int on;
  u32 hid;
} g_screen[MAX_POINTERS];

static void touch_poll(void) {
  if (!dcr_config()->touch)
    return;
  HidTouchScreenState st;
  memset(&st, 0, sizeof st);
  if (!hidGetTouchScreenStates(&st, 1))
    return;
  int w, h, moved = 0;
  dcr_window_size(&w, &h);
  int seen[MAX_POINTERS] = {0};
  for (s32 i = 0; i < st.count; i++) {
    const float x = (float)st.touches[i].x * (float)w / 1280.0f, y = (float)st.touches[i].y * (float)h / 720.0f;
    int slot = -1, free_slot = -1;
    for (int k = 0; k < MAX_POINTERS; k++) {
      if (g_screen[k].on && g_screen[k].hid == st.touches[i].finger_id)
        slot = k;
      else if (!g_screen[k].on && free_slot < 0)
        free_slot = k;
    }
    if (slot < 0) {
      if (free_slot < 0)
        continue;
      slot = free_slot;
      g_screen[slot].on = 1, g_screen[slot].hid = st.touches[i].finger_id;
      finger_down(slot, x, y);
    } else if (g_ptr[slot].x != x || g_ptr[slot].y != y) {
      g_ptr[slot].x = x, g_ptr[slot].y = y;
      moved = 1;
    }
    seen[slot] = 1;
  }
  for (int k = 0; k < MAX_POINTERS; k++)
    if (g_screen[k].on && !seen[k]) {
      g_screen[k].on = 0;
      finger_up(k);
    }
  if (moved) {
    RrEvent *e = touch_event(ACT_MOVE);
    if (e)
      q_push(e);
  }
}

/* ---------------------------------------------------------- the pad */
/* The engine reads the controller by polling the Java side,
 * RRSSAndroidNwInputControllerDelegate (Namco's NwInputController for HID
 * pads): getState(0) "connected", getKeyCode(<Android key code>) pressed or
 * not, getAxisValue(<Android axis>) (rr_java.c). Its AInputQueue handler only
 * acts on BACK (4) and the touch screen. So the pad is read here, on the main
 * thread, into a snapshot those getters answer from. */
static PadState g_pad, g_pad_hh;
static int g_pad_ready;
static volatile u64 g_buttons;
static volatile float g_sticks[4];
/* buttons the game must not see until they are let go (the one that skipped
 * the intro movie would otherwise pick a language) */
static volatile u64 g_swallow;
static volatile int g_swallow_req;

static volatile int g_blocked;

void rr_input_swallow_held(void) { g_swallow_req = 1; }
/* 1: the game sees no buttons (the intro movie plays over it); 0: it sees
 * them again, but not the ones still held from then */
void rr_input_block(int on) {
  g_blocked = on;
  if (!on)
    g_swallow_req = 1;
}

/* Android's key codes, by what the button means on the Switch: A confirms, B
 * goes back, Y and X by their place (left / top). Minus and Plus are both the
 * game's pause (START); held together they close the port. */
static const struct {
  u64 button;
  int key;
} k_keys[] = {
    {HidNpadButton_A, 96 /* BUTTON_A */},   {HidNpadButton_B, 97 /* BUTTON_B */},
    {HidNpadButton_Y, 99 /* BUTTON_X */},   {HidNpadButton_X, 100 /* BUTTON_Y */},
    {HidNpadButton_L, 102 /* L1 */},        {HidNpadButton_R, 103 /* R1 */},
    {HidNpadButton_ZL, 104 /* L2 */},       {HidNpadButton_ZR, 105 /* R2 */},
    {HidNpadButton_Up, 19},                 {HidNpadButton_Down, 20},
    {HidNpadButton_Left, 21},               {HidNpadButton_Right, 22},
    {HidNpadButton_Minus, 108 /* START */}, {HidNpadButton_Plus, 108 /* START */},
    {HidNpadButton_ZR, 96 /* gas, as A */},
};


/* What the delegate's getKeyCode answers: the key's last KeyEvent action,
 * ACTION_DOWN (0) while held, ACTION_UP (1) otherwise. CController takes 0
 * as pressed. */
int rr_pad_key(int code) {
  const u64 b = g_buttons;
  for (unsigned i = 0; i < sizeof k_keys / sizeof k_keys[0]; i++)
    if (k_keys[i].key == code && (b & k_keys[i].button))
      return 0;
  return 1;
}

/* Android's axes: X Y (left stick, down positive), Z RZ (right stick),
 * LTRIGGER RTRIGGER (ZL ZR, all or nothing). */
float rr_pad_axis(int axis) {
  switch (axis) {
  case 0: return g_sticks[0];
  case 1: return -g_sticks[1];
  case 11: return g_sticks[2];
  case 14: return -g_sticks[3];
  case 17: return g_buttons & HidNpadButton_ZL ? 1.0f : 0.0f;
  case 18: return g_buttons & HidNpadButton_ZR ? 1.0f : 0.0f;
  default: return 0.0f;
  }
}

float b_AMotionEvent_getAxisValue(const RrEvent *e, int32_t axis, size_t i) {
  (void)i;
  return axis >= 0 && axis < AXIS_COUNT ? e->axis[axis] : 0.0f;
}

void rr_input_init(void) {
  int fds[2];
  if (b_pipe(fds) != 0)
    debugPrintf("[input] no pipe for the input queue\n");
  g_q.rfd = fds[0], g_q.wfd = fds[1];
  rt_pad_setup(1, 1);
  rt_pad_slot(&g_pad, 0);
  rt_pad_slot(&g_pad_hh, RT_PAD_HANDHELD);
  g_pad_ready = 1;
  hidInitializeTouchScreen();
}

void rr_input_poll(void) {
  touch_poll();
  if (!g_pad_ready)
    return;
  padUpdate(&g_pad);
  padUpdate(&g_pad_hh);
  /* Player 1 and the handheld Joy-Con both count, together: a controller
   * left connected as player 1 (a remote-control tool's virtual pad, say)
   * must not shut out the console's own Joy-Con. Each stick axis takes the
   * one pushed further. */
  u64 buttons = 0;
  float sticks[4] = {0, 0, 0, 0};
  PadState *pads[2] = {&g_pad, &g_pad_hh};
  for (int p = 0; p < 2; p++) {
    if (!padIsConnected(pads[p]))
      continue;
    float st[4] = {0, 0, 0, 0};
    buttons |= rt_pad_read(pads[p], st);
    for (int k = 0; k < 4; k++)
      if (fabsf(st[k]) > fabsf(sticks[k]))
        sticks[k] = st[k];
  }
  for (int k = 0; k < 4; k++)
    g_sticks[k] = sticks[k];
  if (g_swallow_req || g_blocked) { /* everything held now, A to Z */
    g_swallow_req = 0;
    g_swallow = buttons;
  }
  g_swallow &= buttons; /* a button let go counts again */
  const u64 seen = buttons & ~g_swallow;
  if (dcr_config()->log_input && seen != g_buttons)
    debugPrintf("[input] buttons %llx\n", (unsigned long long)seen);
  g_buttons = seen;
}
