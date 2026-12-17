/* rr_patches.c -- fixes to the game's own code, applied after it is mapped.
 *
 * CTutorialGUI::OnGuiAction (libRidgeRacer.so 2.3.7, 0x358564): a tap on the
 * tutorial panel puts the next queued message into the panel's label,
 * CTutorialGUI+12, found once by name (LTutorialText) when the panel is made.
 * On the Switch that lookup comes back empty (the label sits inside a Sprite
 * of the TTutorialPanel template) and the call through the empty pointer was
 * a data abort at 0x358608. The thunk below does what the original five
 * instructions did, but skips the call when there is no label; the game goes
 * on to the next message as before.
 *
 * MenuControllerSlotBase::GetDirection (0x3a3b40): the menu slot a transition
 * leads to. Its table has the four D-Pad directions only (DirTransIndex: 0-3,
 * else -1), but CController::Update also sends transitions 5-8 for the right
 * stick (Android axes Z and RZ). With -1 the lookup read the words before the
 * table and called through them: an instruction abort on the add-on screen
 * (MenuControllerConsumable). The thunk answers "no slot that way" for any
 * transition past 3, which every caller already handles.
 *
 * MenuControllerPage_CarSelectionGUI::ChangeView_TunningView (0x3a8fe8): the
 * D-Pad graph of the upgrade screen. After an upgrade is bought its Buy
 * button (CCarSelectionGUI+0xbc) is hidden and a Get Now button (+0x1f0) is
 * shown in its place, but Get Now has no place in the graph: only touch
 * reached it. After each rebuild the Buy button's slot (page+0x50) is pointed
 * at Get Now while Buy is hidden and Get Now is shown, and back at Buy
 * otherwise, so A on that place presses whichever button is there.
 *
 * Every patch checks the bytes it replaces first, so another build of the
 * library is left alone (logged). MIT.
 */
#include <stdint.h>
#include <string.h>
#include <switch.h>

#include "so_util.h"
#include "util.h"

void rr_apply_patches(so_module *game);

/* where the thunk returns to: 0x358614 in the loaded library */
uintptr_t g_rr_tut_ret;
void rr_tut_thunk(void);

/* entry: r4 = this, r3 = the message queue's front (a std::string*) */
__asm__(".arm\n"
        ".global rr_tut_thunk\n"
        ".type rr_tut_thunk, %function\n"
        "rr_tut_thunk:\n"
        "  ldr r0, [r4, #12]\n"   /* the label */
        "  ldr r1, [r3]\n"        /* the text */
        "  cmp r0, #0\n"
        "  beq 1f\n"
        "  ldr ip, [r0]\n"
        "  ldr ip, [ip, #136]\n"  /* its SetText */
        "  blx ip\n"
        "1:\n"
        "  ldr ip, =g_rr_tut_ret\n"
        "  ldr ip, [ip]\n"
        "  bx ip\n"
        ".ltorg\n");

/* Diagnostics: CTrackScene::SetState (0x27b5e0) logs each race state the
 * game goes to (0 intro ... 6), then runs on. */
uintptr_t g_rr_state_ret;
void rr_state_thunk(void);
void rr_log_state(void *scene, int state);
void rr_log_state(void *scene, int state) {
  static unsigned n;
  if (n++ < 64)
    debugPrintf("[race] scene %p: state %d\n", scene, state);
}
__asm__(".arm\n"
        ".global rr_state_thunk\n"
        ".type rr_state_thunk, %function\n"
        "rr_state_thunk:\n"
        "  push {r0-r3, ip, lr}\n"
        "  bl rr_log_state\n"
        "  pop {r0-r3, ip, lr}\n"
        "  push {r4, r5, r6, r7, r8, r9, sl, fp, lr}\n" /* the two replaced */
        "  add fp, sp, #32\n"
        "  ldr ip, =g_rr_state_ret\n"
        "  ldr ip, [ip]\n"
        "  bx ip\n"
        ".ltorg\n");

uintptr_t g_rr_dir_ret;
void rr_dir_getnow(uint8_t *slot);
void rr_dir_thunk(void);
/* entry: r0 = the slot, r1 = the transition */
__asm__(".arm\n"
        ".global rr_dir_thunk\n"
        ".type rr_dir_thunk, %function\n"
        "rr_dir_thunk:\n"
        "  cmp r1, #3\n"
        "  movhi r0, #0\n"
        "  bxhi lr\n"
        "  push {r0-r3, ip, lr}\n"
        "  bl rr_dir_getnow\n"
        "  pop {r0-r3, ip, lr}\n"
        "  push {r3, r4, r5, r6, fp, lr}\n" /* the two replaced */
        "  add fp, sp, #20\n"
        "  ldr ip, =g_rr_dir_ret\n"
        "  ldr ip, [ip]\n"
        "  bx ip\n"
        ".ltorg\n");

uintptr_t g_rr_tv_ret;
void rr_tv_thunk(void);
void rr_getnow_fix(uint8_t *page);
static int frame_shown(const uint8_t *f) {
  for (int depth = 0; f && depth < 64; depth++, f = *(const uint8_t *const *)(f + 16))
    if (!f[12])
      return 0;
  return 1;
}
/* Point the page slot at slot_off at Get Now while its own button (gui+buy_off)
 * is hidden and Get Now is shown, and back at its own button otherwise. */
static void getnow_retarget(uint8_t *page, unsigned slot_off, unsigned buy_off, const char *screen) {
  uint8_t *gui = *(uint8_t **)(page + 0x2c);
  uint8_t *slot = *(uint8_t **)(page + slot_off);
  if (!gui || !slot)
    return;
  uint8_t *buy = *(uint8_t **)(gui + buy_off), *now = *(uint8_t **)(gui + 0x1f0);
  if (!buy || !now)
    return;
  uint8_t *want = !frame_shown(buy) && frame_shown(now) ? now : buy;
  uint8_t **frame = (uint8_t **)(slot + 12);
  if (*frame != want) {
    debugPrintf("[patch] %s: the Buy place now presses %s\n", screen, want == now ? "Get Now" : "Buy");
    *frame = want;
  }
}
/* the vtable of MenuControllerPage_CarSelectionGUI, seen when one of its views is built */
static const void *g_car_page_vt;
/* a machine screen page whose D-Pad loop is rebuilt once Get Now is gone */
static uint8_t *g_relink_page;
uintptr_t g_rr_base_view;
void rr_getnow_fix(uint8_t *page) {
  g_car_page_vt = *(const void **)page;
  getnow_retarget(page, 0x50, 0xbc, "upgrade screen");
}

/*
 * The same for a car bought on the machine screen: ChangeView_BaseView
 * (0x3a9064) links only the visible slots of its list into a D-Pad loop,
 * and Get Now (page+0x60) is not in that list. The car's Buy button
 * (page+0x54, gui+0x1e8) is, so it takes Get Now's frame before the loop
 * is built.
 */
uintptr_t g_rr_bv_ret;
void rr_bv_thunk(void);
void rr_getnow_base(uint8_t *page);
void rr_getnow_base(uint8_t *page) {
  g_car_page_vt = *(const void **)page;
  getnow_retarget(page, 0x54, 0x1e8, "machine screen");
}
/*
 * A view's D-Pad loop is built only when the view changes, not when an
 * order turns Buy into Get Now while the player stays on it. So the Buy
 * places are checked again on every D-Pad move on the car selection page
 * (MenuControllerSlotBase::GetDirection, slot+4 = its page). The Buy slot
 * stays linked in the loop, so the cursor reaches it, now showing Get Now.
 */
void rr_dir_getnow(uint8_t *slot) {
  uint8_t *page = slot ? *(uint8_t **)(slot + 4) : NULL;
  if (!page || !g_car_page_vt || *(const void **)page != g_car_page_vt)
    return;
  if (page == g_relink_page) {
    uint8_t *gui = *(uint8_t **)(page + 0x2c);
    if (gui && !frame_shown(*(uint8_t **)(gui + 0x1f0))) {
      g_relink_page = NULL;
      debugPrintf("[patch] machine screen: the car arrived, its D-Pad loop is rebuilt\n");
      ((void (*)(uint8_t *, int, uint8_t *))g_rr_base_view)(page, 0, NULL); /* links only, cursor stays */
    }
  }
  getnow_retarget(page, 0x50, 0xbc, "upgrade screen");
  getnow_retarget(page, 0x54, 0x1e8, "machine screen");
}
/* entry: r0 = the page, r1-r2 the view's arguments */
__asm__(".arm\n"
        ".global rr_bv_thunk\n"
        ".type rr_bv_thunk, %function\n"
        "rr_bv_thunk:\n"
        "  push {r0-r3, ip, lr}\n"
        "  bl rr_getnow_base\n"
        "  pop {r0-r3, ip, lr}\n"
        "  push {r4, r5, r6, fp, lr}\n" /* the two replaced */
        "  add fp, sp, #16\n"
        "  ldr ip, =g_rr_bv_ret\n"
        "  ldr ip, [ip]\n"
        "  bx ip\n"
        ".ltorg\n");
/* entry: r0 = the page, r1-r3 the view's arguments */
__asm__(".arm\n"
        ".global rr_tv_thunk\n"
        ".type rr_tv_thunk, %function\n"
        "rr_tv_thunk:\n"
        "  push {r4, lr}\n"
        "  mov r4, r0\n"
        "  bl 1f\n"
        "  mov r0, r4\n"
        "  bl rr_getnow_fix\n"
        "  pop {r4, pc}\n"
        "1:\n"
        "  sub ip, r1, #1\n" /* the two replaced */
        "  cmp ip, #2\n"
        "  ldr ip, =g_rr_tv_ret\n"
        "  ldr ip, [ip]\n"
        "  bx ip\n"
        ".ltorg\n");

/*
 * PlayerProfile::GetItemDeliverySpeedUpCost(GameID) returns a Currency
 * through the pointer in r0. The Premium mod made it "mov r0, #0; bx lr"
 * (deliveries take 0 s, so speeding one up is meant to be free), which
 * leaves the caller's Currency unfilled. CCarSelectionGUI::SpeedUpDelivery
 * then checks whatever was on the stack against the player's money: when
 * that is more than the player has, Get Now does nothing (the mod also
 * emptied the can't-afford popup). A tap and a button press reach it with
 * different stacks, which is why Get Now worked by touch but not with A.
 * Fill in the price the mod meant: zero, via Currency::CreatePrice(0, 0, 0).
 */
uintptr_t g_rr_create_price;
void rr_cost_thunk(void);
/* entry: r0 = the Currency to fill in */
__asm__(".arm\n"
        ".global rr_cost_thunk\n"
        ".type rr_cost_thunk, %function\n"
        "rr_cost_thunk:\n"
        "  push {r4, lr}\n"
        "  mov r4, r0\n"
        "  mov r1, #0\n"
        "  mov r2, #0\n"
        "  mov r3, #0\n"
        "  ldr ip, =g_rr_create_price\n"
        "  ldr ip, [ip]\n"
        "  blx ip\n"
        "  mov r0, r4\n"
        "  pop {r4, pc}\n"
        ".ltorg\n");

/*
 * MenuControllerPage_CarSelectionGUI::ChangeControllerGraph (0x3a935c) takes
 * a confirm (action 32) on Get Now as the upgrade screen's Get Now and builds
 * the upgrade screen's D-Pad loop, even when Get Now was pressed for a car on
 * the machine screen. The machine screen then has no loop and the cursor is
 * lost until the player leaves it. (On a phone Get Now is only tapped, and
 * a tap needs no loop.) For a car (gui+0x278 clear: no upgrade view), build
 * the machine screen's loop instead, with the cursor on the car list, and
 * once more on the first D-Pad move after Get Now is gone.
 */
uintptr_t g_rr_ccg_ret;
void rr_ccg_thunk(void);
int rr_ccg_car_getnow(uint8_t *page, int action, uint8_t *frame);
int rr_ccg_car_getnow(uint8_t *page, int action, uint8_t *frame) {
  if (action != 32 || !frame || !g_car_page_vt || *(const void **)page != g_car_page_vt)
    return 0;
  uint8_t *gui = *(uint8_t **)(page + 0x2c);
  if (!gui || frame != *(uint8_t **)(gui + 0x1f0) || gui[0x278])
    return 0;
  debugPrintf("[patch] machine screen: Get Now on a car keeps the machine screen's D-Pad loop\n");
  ((void (*)(uint8_t *, int, uint8_t *))g_rr_base_view)(page, 1, *(uint8_t **)(gui + 0x5c));
  /* The car's add-ons, wrench and Race button only show once the screen has
   * been refreshed, so the loop is built again on the next D-Pad move. */
  g_relink_page = page;
  return 1;
}
/* entry: r0 = the page, r1 = the action, r2 = the frame */
__asm__(".arm\n"
        ".global rr_ccg_thunk\n"
        ".type rr_ccg_thunk, %function\n"
        "rr_ccg_thunk:\n"
        "  push {r0-r3, ip, lr}\n"
        "  bl rr_ccg_car_getnow\n"
        "  cmp r0, #0\n"
        "  pop {r0-r3, ip, lr}\n"
        "  bxne lr\n"
        "  cmp r1, #64\n" /* the two replaced */
        "  push {r4, r5, fp, lr}\n"
        "  ldr ip, =g_rr_ccg_ret\n"
        "  ldr ip, [ip]\n"
        "  bx ip\n"
        ".ltorg\n");

static const uint32_t k_tut_orig[5] = {0xe590000c, 0xe5931000, 0xe5903000, 0xe5933088, 0xe12fff33};

void rr_apply_patches(so_module *game) {
  const uintptr_t base = (uintptr_t)game->load_virtbase;
  const uintptr_t at = base + 0x358600;
  if (memcmp((const void *)at, k_tut_orig, sizeof k_tut_orig) != 0) {
    debugPrintf("[patch] CTutorialGUI::OnGuiAction: other code at 0x358600, not patched\n");
    return;
  }
  static const uint32_t k_state_orig[2] = {0xe92d4ff0, 0xe28db020};
  if (memcmp((const void *)(base + 0x27b5e0), k_state_orig, sizeof k_state_orig) == 0) {
    g_rr_state_ret = base + 0x27b5e8;
    hook_arm(base + 0x27b5e0, (uintptr_t)&rr_state_thunk);
  }
  static const uint32_t k_dir_orig[2] = {0xe92d4878, 0xe28db014};
  if (memcmp((const void *)(base + 0x3a3b40), k_dir_orig, sizeof k_dir_orig) == 0) {
    g_rr_dir_ret = base + 0x3a3b48;
    hook_arm(base + 0x3a3b40, (uintptr_t)&rr_dir_thunk);
    debugPrintf("[patch] MenuControllerSlotBase::GetDirection: right-stick transitions lead nowhere\n");
  } else {
    debugPrintf("[patch] MenuControllerSlotBase::GetDirection: other code at 0x3a3b40, not patched\n");
  }
  static const uint32_t k_tv_orig[2] = {0xe241c001, 0xe35c0002};
  if (memcmp((const void *)(base + 0x3a8fe8), k_tv_orig, sizeof k_tv_orig) == 0) {
    g_rr_tv_ret = base + 0x3a8ff0;
    hook_arm(base + 0x3a8fe8, (uintptr_t)&rr_tv_thunk);
    debugPrintf("[patch] upgrade screen: Get Now joins the D-Pad graph\n");
  } else {
    debugPrintf("[patch] upgrade screen: other code at 0x3a8fe8, not patched\n");
  }
  static const uint32_t k_bv_orig[2] = {0xe92d4870, 0xe28db010};
  if (memcmp((const void *)(base + 0x3a9064), k_bv_orig, sizeof k_bv_orig) == 0) {
    g_rr_bv_ret = base + 0x3a906c;
    hook_arm(base + 0x3a9064, (uintptr_t)&rr_bv_thunk);
    debugPrintf("[patch] machine screen: Get Now joins the D-Pad loop\n");
    static const uint32_t k_ccg_orig[2] = {0xe3510040, 0xe92d4830};
    if (memcmp((const void *)(base + 0x3a935c), k_ccg_orig, sizeof k_ccg_orig) == 0) {
      g_rr_base_view = base + 0x3a9064;
      g_rr_ccg_ret = base + 0x3a9364;
      hook_arm(base + 0x3a935c, (uintptr_t)&rr_ccg_thunk);
      debugPrintf("[patch] machine screen: Get Now on a car keeps its D-Pad loop\n");
    }
  } else {
    debugPrintf("[patch] machine screen: other code at 0x3a9064, not patched\n");
  }
  static const uint32_t k_cost_orig[2] = {0xe3a00000, 0xe12fff1e}; /* the mod's stub */
  static const uint32_t k_price_orig[2] = {0xe92d0830, 0xe3a05000};
  if (memcmp((const void *)(base + 0x2ad644), k_cost_orig, sizeof k_cost_orig) == 0 &&
      memcmp((const void *)(base + 0x2914f8), k_price_orig, sizeof k_price_orig) == 0) {
    g_rr_create_price = base + 0x2914f8;
    hook_arm(base + 0x2ad644, (uintptr_t)&rr_cost_thunk);
    debugPrintf("[patch] PlayerProfile::GetItemDeliverySpeedUpCost: returns a real zero price\n");
  } else {
    debugPrintf("[patch] PlayerProfile::GetItemDeliverySpeedUpCost: other code at 0x2ad644, not patched\n");
  }
  g_rr_tut_ret = base + 0x358614;
  hook_arm(at, (uintptr_t)&rr_tut_thunk);
  debugPrintf("[patch] CTutorialGUI::OnGuiAction: an empty tutorial label is skipped\n");
}
