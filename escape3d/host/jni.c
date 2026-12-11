/* A small JNI: the library calls back into "Java" (kr.co.infraware.SilentHill.JniAdapter.JniToJava)
 * for files, text pictures, settings, sound and menus. Those methods are implemented here in C. */
#include "host.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { J_CLASS = 1, J_STRING, J_BYTES, J_INTS };
typedef struct { int kind, global, len; char *str; uint8_t *data; } JObj;

static uint32_t env_ptr, env_table[240], vm_ptr, vm_table[8];
static int last_img_info[4], text_lines;

static JObj *jo(uint32_t h) { return (JObj *)PTR(h); }
size_t jni_live_bytes; int jni_live_objs;
static uint32_t *locals; static int nlocals, caplocals;
static uint32_t new_obj(int kind) { jni_live_objs++; JObj *o = (JObj *)calloc(1, sizeof(JObj)); o->kind = kind;
    if (kind != J_CLASS) { if (nlocals == caplocals) { caplocals = caplocals ? caplocals * 2 : 256; locals = (uint32_t *)realloc(locals, caplocals * 4); } locals[nlocals++] = GADDR(o); }
    return GADDR(o); }
uint32_t jni_new_string(const char *s) { uint32_t h = new_obj(J_STRING); jo(h)->str = strdup(s); jo(h)->len = (int)strlen(s); return h; }
uint32_t jni_new_bytes(const void *d, int n) {
    uint32_t h = new_obj(J_BYTES); JObj *o = jo(h); o->len = n; o->data = (uint8_t *)malloc(n > 0 ? n : 1);
    if (d && n > 0) memcpy(o->data, d, n); return h;
}
uint32_t jni_take_bytes(uint8_t *d, int n) { jni_live_bytes += n; uint32_t h = new_obj(J_BYTES); jo(h)->len = n; jo(h)->data = d; return h; }
static uint32_t new_ints(const int *v, int n) { uint32_t h = new_obj(J_INTS); jo(h)->len = n; jo(h)->data = (uint8_t *)malloc(n * 4); memcpy(jo(h)->data, v, n * 4); return h; }
static void free_obj(uint32_t h) {
    JObj *o = jo(h); if (!o || o->global || o->kind == J_CLASS || !o->kind) return;
    jni_live_objs--; if (o->kind == J_BYTES) jni_live_bytes -= o->len;
    free(o->str); free(o->data); o->str = NULL; o->data = NULL; o->kind = 0;   /* the handle itself goes when its call returns */
}
/* like Java: local references die when the native call that made them returns to "Java" */
void jni_release_locals(void) {
    int k = 0;
    for (int i = 0; i < nlocals; i++) {
        JObj *o = jo(locals[i]);
        if (o->global) { locals[k++] = locals[i]; continue; }
        free_obj(locals[i]); free(o);
    }
    nlocals = k;
}
static const char *jstr(uint32_t h) { return h && jo(h)->kind == J_STRING ? jo(h)->str : ""; }

/* ---------------------------------------------------------------- the Java methods */
typedef struct { const char *name, *sig; } JMethod;
static const JMethod methods[] = {
    { "jni_LoadFile", "(Ljava/lang/String;Ljava/lang/String;)[B" },
    { "jni_CurrentTimeMillis", "()J" },
    { "jni_Image2Texture", "(Ljava/lang/String;)[B" },
    { "jni_GetImgInfo", "()[I" },
    { "jni_GetTextLineLen", "()I" },
    { "jni_MultiLineText2Texture", "(Ljava/lang/String;FFFLjava/lang/String;F)[B" },
    { "jni_SetInt2SharedPreferences", "(Ljava/lang/String;I)V" },
    { "jni_GetInt2SharedPreferences", "(Ljava/lang/String;)I" },
    { "jni_SetBool2SharedPreferences", "(Ljava/lang/String;Z)V" },
    { "jni_GetBool2SharedPreferences", "(Ljava/lang/String;)Z" },
    { "jni_GetAbsTime", "()D" },
    { "jni_ShowPauseMenu", "()V" }, { "jni_ShowGameOver", "()V" }, { "jni_ShowResult", "()V" },
    { "jni_SoundManager_init", "(FZ)V" },
    { "jni_SoundManager_play2DSound", "(II)V" },
    { "jni_SoundManager_play3DSound", "(IFFFFI)V" },
    { "jni_SoundManager_setMasterVolume", "(FI)Z" },
    { "jni_SoundManager_setAttributeVolume", "(IFI)V" },
    { "jni_SoundManager_setListenerPos", "(FFF)V" },
    { "jni_Sound_stop", "(II)V" },
    { "jni_Sound_setFade", "(FIZI)V" },
    { "jni_Sound_setVolume", "(FI)V" },
    { "jni_Sound_isPlaying", "(I)Z" },
    { "jni_GoTitle", "()V" },
    { "jni_ActVibration", "()V" },
    { "jni_ReleaseByteArray", "([B)V" },
};
#define NMETH ((int)(sizeof methods / sizeof methods[0]))

/* arguments read from a va_list (pointer to words; 64-bit values 8-aligned, floats passed as double) */
typedef struct { uint32_t p; } Va;
static uint32_t va_w(Va *v) { uint32_t x = LD32(v->p); v->p += 4; return x; }
static double va_d(Va *v) { v->p = (v->p + 7) & ~7u; uint32_t lo = va_w(v), hi = va_w(v); return r2d(lo, hi); }

typedef struct { uint32_t i[8]; double d[8]; } Args;
static void read_args(const char *sig, Va *v, Args *a) {
    int k = 0;
    for (const char *s = sig + 1; *s && *s != ')'; s++, k++) {
        if (*s == 'L') { a->i[k] = va_w(v); while (*s != ';') s++; }
        else if (*s == '[') { a->i[k] = va_w(v); s++; if (*s == 'L') while (*s != ';') s++; }
        else if (*s == 'F' || *s == 'D') a->d[k] = va_d(v);
        else if (*s == 'J') { v->p = (v->p + 7) & ~7u; a->i[k] = va_w(v); va_w(v); }
        else a->i[k] = va_w(v);
    }
}

/* returns the result in r0 (r1 for long/double) */
static void invoke(int m, Args *a) {
    const char *n = methods[m].name;
    uint32_t r0 = 0, r1 = 0;
    if (!strcmp(n, "jni_LoadFile")) {
        int len = 0, info[4] = { 0 };
        uint8_t *d = plat_load_resource(jstr(a->i[0]), jstr(a->i[1]), &len, info);
        if (info[0]) memcpy(last_img_info, info, sizeof info);
        r0 = d ? jni_take_bytes(d, len) : 0;
    } else if (!strcmp(n, "jni_CurrentTimeMillis")) {
        uint64_t t = plat_millis(); r0 = (uint32_t)t; r1 = (uint32_t)(t >> 32);
    } else if (!strcmp(n, "jni_Image2Texture")) {
        int len = 0; uint8_t *d = plat_image_texture(jstr(a->i[0]), &len, last_img_info);
        r0 = d ? jni_take_bytes(d, len) : 0;
    } else if (!strcmp(n, "jni_GetImgInfo")) {
        r0 = new_ints(last_img_info, 4);
    } else if (!strcmp(n, "jni_GetTextLineLen")) {
        r0 = (uint32_t)text_lines;
    } else if (!strcmp(n, "jni_MultiLineText2Texture")) {
        int len = 0;
        uint8_t *d = plat_text_texture(jstr(a->i[0]), (float)a->d[1], (float)a->d[2], (float)a->d[3], jstr(a->i[4]), (float)a->d[5], &len, last_img_info, &text_lines);
        r0 = d ? jni_take_bytes(d, len) : 0;
    } else if (!strcmp(n, "jni_SetInt2SharedPreferences")) {
        plat_pref_set(jstr(a->i[0]), (int)a->i[1]);
    } else if (!strcmp(n, "jni_GetInt2SharedPreferences")) {
        r0 = (uint32_t)plat_pref_get(jstr(a->i[0]));
    } else if (!strcmp(n, "jni_SetBool2SharedPreferences")) {
        plat_pref_set(jstr(a->i[0]), a->i[1] & 255 ? 1 : 0);
    } else if (!strcmp(n, "jni_GetBool2SharedPreferences")) {
        r0 = plat_pref_get(jstr(a->i[0])) ? 1 : 0;
    } else if (!strcmp(n, "jni_GetAbsTime")) {
        double t = (double)plat_millis(); r0 = d2lo(t); r1 = d2hi(t);
    } else if (!strcmp(n, "jni_ShowPauseMenu")) { plat_ui_event(UI_PAUSE);
    } else if (!strcmp(n, "jni_ShowGameOver")) { plat_ui_event(UI_GAMEOVER);
    } else if (!strcmp(n, "jni_ShowResult")) { plat_ui_event(UI_RESULT);
    } else if (!strcmp(n, "jni_GoTitle")) { plat_ui_event(UI_TITLE);
    } else if (!strcmp(n, "jni_ActVibration")) {
    } else if (!strcmp(n, "jni_SoundManager_init")) { snd_init();
    } else if (!strcmp(n, "jni_SoundManager_play2DSound")) { snd_play2d((int)a->i[0]);
    } else if (!strcmp(n, "jni_SoundManager_play3DSound")) { snd_play3d((int)a->i[0], (float)a->d[1], (float)a->d[2], (float)a->d[3], (float)a->d[4]);
    } else if (!strcmp(n, "jni_SoundManager_setMasterVolume")) { snd_master((float)a->d[0]); r0 = 1;
    } else if (!strcmp(n, "jni_SoundManager_setAttributeVolume")) { snd_attr_volume((int)a->i[0], (float)a->d[1]);
    } else if (!strcmp(n, "jni_SoundManager_setListenerPos")) { snd_listener((float)a->d[0], (float)a->d[1], (float)a->d[2]);
    } else if (!strcmp(n, "jni_Sound_stop")) { snd_stop((int)a->i[1]);
    } else if (!strcmp(n, "jni_Sound_setFade")) { snd_fade((float)a->d[0], (int)a->i[1], a->i[2] & 255, (int)a->i[3]);
    } else if (!strcmp(n, "jni_Sound_setVolume")) { snd_volume((float)a->d[0], (int)a->i[1]);
    } else if (!strcmp(n, "jni_Sound_isPlaying")) { r0 = snd_playing((int)a->i[0]);
    } else if (!strcmp(n, "jni_ReleaseByteArray")) { free_obj(a->i[0]);
    } else host_log("JNI method %s not implemented", n);
    cpu.r[0] = r0; cpu.r[1] = r1;
}

/* ---------------------------------------------------------------- JNIEnv functions */
static void j_unimpl(int slot) { host_log("JNI function slot %d not implemented", slot); RET(0); }
#define SLOT(n) static void j_##n(void)
SLOT(GetVersion) { RET(0x00010006); }
SLOT(FindClass) { uint32_t h = new_obj(J_CLASS); jo(h)->str = strdup((const char *)PTR(ARG(1))); jo(h)->global = 1; RET(h); }
SLOT(ExceptionOccurred) { RET(0); }
SLOT(ExceptionClear) { }
SLOT(ExceptionCheck) { RET(0); }
SLOT(NewGlobalRef) { if (ARG(1)) jo(ARG(1))->global = 1; RET(ARG(1)); }
SLOT(DeleteGlobalRef) { }
SLOT(DeleteLocalRef) { free_obj(ARG(1)); }
SLOT(GetStaticMethodID) {
    const char *name = (const char *)PTR(ARG(2));
    for (int i = 0; i < NMETH; i++) if (!strcmp(methods[i].name, name)) { RET(i + 1); return; }
    host_log("JNI: unknown static method %s %s", name, (const char *)PTR(ARG(3)));
    RET(0);
}
static void call_v(uint32_t mid, uint32_t va) {
    if (!mid || (int)mid > NMETH) { cpu.r[0] = cpu.r[1] = 0; return; }
    Args a; memset(&a, 0, sizeof a); Va v = { va };
    read_args(methods[mid - 1].sig, &v, &a);
    invoke((int)mid - 1, &a);
}
static void call_dots(void) {
    /* (env, cls, mid, ...): the variadic words start at r3; spill r3 below the stack arguments */
    uint32_t mid = ARG(2);
    uint32_t tmp = cpu.r[13] - 4; uint32_t save = LD32(tmp);
    ST32(tmp, cpu.r[3]);
    call_v(mid, tmp);
    ST32(tmp, save);
}
SLOT(CallStaticV) { call_v(ARG(2), ARG(3)); }
SLOT(CallStaticA) { host_log("JNI CallStatic*MethodA not supported"); RET(0); }
SLOT(NewStringUTF) { RET(ARG(1) ? jni_new_string((const char *)PTR(ARG(1))) : 0); }
SLOT(GetStringUTFChars) { if (ARG(2)) ST8(ARG(2), 0); RET(GADDR(jo(ARG(1))->str)); }
SLOT(ReleaseStringUTFChars) { }
SLOT(GetStringUTFLength) { RET(jo(ARG(1))->len); }
SLOT(GetArrayLength) { RET(ARG(1) ? jo(ARG(1))->len : 0); }
SLOT(NewByteArray) { RET(jni_new_bytes(0, (int)ARG(1))); }
SLOT(GetArrayElements) { if (ARG(2)) ST8(ARG(2), 0); RET(ARG(1) ? GADDR(jo(ARG(1))->data) : 0); }
SLOT(ReleaseArrayElements) { }
SLOT(GetByteArrayRegion) { JObj *o = jo(ARG(1)); memcpy(PTR(ARG(4)), o->data + ARG(2), ARG(3)); }
SLOT(SetByteArrayRegion) { JObj *o = jo(ARG(1)); memcpy(o->data + ARG(2), PTR(ARG(4)), ARG(3)); }
SLOT(GetIntArrayRegion) { JObj *o = jo(ARG(1)); memcpy(PTR(ARG(4)), o->data + ARG(2) * 4, ARG(3) * 4); }
SLOT(GetJavaVM) { ST32(ARG(1), vm_ptr); RET(0); }
SLOT(GetObjectClass) { RET(new_obj(J_CLASS)); }
SLOT(PushLocalFrame) { RET(0); }
SLOT(PopLocalFrame) { RET(ARG(1)); }
SLOT(EnsureLocalCapacity) { RET(0); }
static void vm_GetEnv(void) { ST32(ARG(1), env_ptr); RET(0); }
static void vm_Attach(void) { ST32(ARG(1), env_ptr); RET(0); }
static void vm_Detach(void) { RET(0); }

#define NSLOTS 230
#define UNIMPL_N(n) static void ju_##n(void) { j_unimpl(n); }
#include "jni_unimpl.inc"

uint32_t jni_env_addr(void) { return env_ptr; }

void jni_init(void) {
    for (int i = 0; i < NSLOTS; i++) env_table[i] = host_addr(unimpl_fns[i], "jni");
    #define SET(i, f) env_table[i] = host_addr(j_##f, #f)
    SET(4, GetVersion); SET(6, FindClass); SET(15, ExceptionOccurred); SET(17, ExceptionClear); SET(228, ExceptionCheck);
    SET(19, PushLocalFrame); SET(20, PopLocalFrame); SET(26, EnsureLocalCapacity);
    SET(21, NewGlobalRef); SET(22, DeleteGlobalRef); SET(23, DeleteLocalRef); SET(25, NewGlobalRef); SET(31, GetObjectClass);
    SET(113, GetStaticMethodID);
    for (int i = 114; i <= 143; i++) {
        int k = (i - 114) % 3;
        if (k == 0) env_table[i] = host_addr(call_dots, "CallStatic..."); else if (k == 1) SET(i, CallStaticV); else SET(i, CallStaticA);
    }
    SET(167, NewStringUTF); SET(168, GetStringUTFLength); SET(169, GetStringUTFChars); SET(170, ReleaseStringUTFChars);
    SET(171, GetArrayLength); SET(176, NewByteArray);
    for (int i = 183; i <= 190; i++) SET(i, GetArrayElements);
    for (int i = 191; i <= 198; i++) SET(i, ReleaseArrayElements);
    SET(222, GetArrayElements); SET(223, ReleaseArrayElements);
    SET(200, GetByteArrayRegion); SET(208, SetByteArrayRegion); SET(203, GetIntArrayRegion);
    SET(219, GetJavaVM);
    env_ptr = GADDR(malloc(4));
    ST32(env_ptr, GADDR(env_table));
    for (int i = 0; i < 8; i++) vm_table[i] = host_addr(unimpl_fns[0], "jvm");
    vm_table[4] = host_addr(vm_Attach, "AttachCurrentThread"); vm_table[5] = host_addr(vm_Detach, "DetachCurrentThread");
    vm_table[6] = host_addr(vm_GetEnv, "GetEnv"); vm_table[7] = host_addr(vm_Attach, "AttachCurrentThreadAsDaemon");
    vm_ptr = GADDR(malloc(4));
    ST32(vm_ptr, GADDR(vm_table));
}
