/* The game's driver: what SilentHillActivity / MainRenderer did, calling the recompiled library. */
#include "host.h"
#include "platform.h"
#include "gles.h"
#include "app.h"
#include <stdio.h>
#include <string.h>

static uint32_t env, f_frame, f_touch, f_accel, f_setgf, f_getgf, f_start, f_restart, f_retry, f_next, f_title;
static uint32_t f_resetmuteki;
int app_w, app_h;
static int pending_ui;

void jni_release_locals(void);
#define JNI(name) guest_sym("Java_kr_co_infraware_SilentHill_JniAdapter_JniToNative_" name)

int gf_get(int k) { return (int)guest_call(f_getgf, 3, env, 0, (uint32_t)k); }
void gf_set(int k, int v) { guest_call(f_setgf, 4, env, 0, (uint32_t)k, (uint32_t)v); jni_release_locals(); }

void plat_ui_event(int ev) { pending_ui = ev; host_log("game asks for screen %d", ev); }
int app_take_ui_event(void) { int e = pending_ui; pending_ui = 0; return e; }

int app_init(const char *dir, int w, int h) {
    plat_set_dir(dir);
    char p[600]; snprintf(p, sizeof p, "%s/lib/libJniAdapter.so", dir);
    jni_init();
    if (rt_load(p) != 0) return -1;
    app_w = w; app_h = h;
    gles_init(w, h);
    { extern int gl_landscape; if (gl_landscape) be_init(480, 272); else be_init(w, h); }
    env = jni_env_addr();
    f_frame = JNI("frame"); f_touch = JNI("onTouchEvent"); f_accel = JNI("onAccelerationChanged");
    f_setgf = JNI("setGFIntValue"); f_getgf = JNI("getGFIntValue"); f_start = JNI("startGame");
    f_restart = JNI("restartGame"); f_retry = JNI("retryGame"); f_next = JNI("nextStage"); f_title = JNI("returnToTitle");
    f_resetmuteki = JNI("resetMuteki");
    /* first run defaults (SilentHillActivity.initialize) */
    if (!plat_pref_get("IsNotFirstRun")) {
        plat_pref_set("IsNotFirstRun", 1); plat_pref_set("SaveSoundOn", 1); plat_pref_set("SaveViberateOn", 1);
        plat_pref_set("SaveControlUpdown", 0); plat_pref_set("SaveControlLeftRight", 0); plat_pref_set("SaveTriggerType", 0);
        plat_pref_set("SaveTriggerSensitivity", 1); plat_pref_set("SaveClearStages", 0); plat_pref_set("SaveHumanEnding", 0);
    }
    if (!plat_pref_get("PortControls")) {   /* this port's "Normal" camera = the game's inverted one */
        plat_pref_set("PortControls", 1); plat_pref_set("SaveControlUpdown", 1); plat_pref_set("SaveControlLeftRight", 1);
    }
    guest_call(JNI("init"), 2, env, 0); jni_release_locals();
    snd_init();
    guest_call(JNI("gfInit"), 2, env, 0); jni_release_locals();
    guest_call(JNI("applicationDidFinishLaunching"), 4, env, 0, (uint32_t)w, (uint32_t)h); jni_release_locals();
    host_log("game initialised");
    return 0;
}

void app_start_stage(int stage, int ptype, int tutorial, int ending) {
    gf_set(GF_STAGENUM, stage); gf_set(GF_PLAYERTYPE, ptype);
    gf_set(GF_ISTUTORIAL, tutorial); gf_set(GF_ISENDING, ending);
    gf_set(GF_INTITLE, 0);
    guest_call(f_start, 2, env, 0); jni_release_locals();
}
void app_frame(void) { guest_call(f_frame, 2, env, 0); jni_release_locals(); }
void app_touch(int action, float x, float y) { guest_call(f_touch, 5, env, 0, (uint32_t)action, f2u(x), f2u(y)); jni_release_locals(); }
void app_accel(float x, float y, float z) { guest_call(f_accel, 5, env, 0, f2u(x), f2u(y), f2u(z)); jni_release_locals(); }
void app_restart(void) { guest_call(f_restart, 2, env, 0); jni_release_locals(); }
void app_retry(int yes) { guest_call(f_retry, 3, env, 0, (uint32_t)yes); jni_release_locals(); }
void app_next_stage(void) { guest_call(f_next, 2, env, 0); jni_release_locals(); }
void app_return_title(void) { guest_call(f_title, 2, env, 0); jni_release_locals(); }
void app_reset_muteki(void) { guest_call(f_resetmuteki, 2, env, 0); jni_release_locals(); }

/* the player's bullets (GF_Main: cylinder at +0x4d1, spare at +0x4d2): 0 and 0 means the steel pipe */
int app_out_of_bullets(void) {
    uint32_t nm = guest_call(img_base + 0x34885, 0); if (!nm) return 0;
    uint32_t gf = LD32(nm); if (!gf) return 0;
    return LD8(gf + 0x4d1) == 0 && LD8(gf + 0x4d2) == 0;
}
