/* A small JNI for libifruit.so. The library builds its whole user interface by calling Java classes
 * (com/rockstargames/hal/and*); those classes are implemented in C (hal.c) and registered here by
 * class name, method name and signature. */
#include "host.h"
#include "jni_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- objects */
static JObj *new_jobj(int kind, const char *cls) {
    JObj *o = (JObj *)calloc(1, sizeof(JObj)); o->kind = kind; o->cls = cls; o->refs = 1; return o;
}
static JObj *locals[4096]; static int nlocals;
static void track_local(JObj *o) { if (nlocals < 4096) locals[nlocals++] = o; }
uint32_t jni_obj(const char *cls, void *impl) { JObj *o = new_jobj(J_OBJ, cls); o->impl = impl; return GADDR(o); }
uint32_t jni_string(const char *s) { JObj *o = new_jobj(J_STRING, "java/lang/String"); o->str = strdup(s ? s : ""); o->len = (int)strlen(o->str); track_local(o); return GADDR(o); }
uint32_t jni_array(int elem, int n, const void *d) {
    JObj *o = new_jobj(J_ARRAY, "[");
    o->elem = elem; o->len = n; o->data = (uint8_t *)calloc(n > 0 ? n : 1, elem);
    if (d && n > 0) memcpy(o->data, d, (size_t)n * elem);
    track_local(o); return GADDR(o);
}
JObj *jo(uint32_t h) { return (JObj *)PTR(h); }
const char *jni_str(uint32_t h) { JObj *o = jo(h); return o && o->kind == J_STRING ? o->str : ""; }
static void drop(JObj *o) { if (!o || o->global) return; free(o->str); free(o->data); o->str = NULL; o->data = NULL; o->kind = 0; free(o); }
/* strings and arrays made for one native call die when it returns to "Java" */
void jni_release_locals(void) { for (int i = 0; i < nlocals; i++) drop(locals[i]); nlocals = 0; }

/* ---------------------------------------------------------------- classes and methods */
typedef struct { const char *cls, *name, *sig; JFn fn; int is_static; } JMethodDef;
#define MAXM 1024
static JMethodDef meths[MAXM]; static int nmeths;
void jni_register(const char *cls, const char *name, const char *sig, JFn fn, int is_static) {
    if (nmeths < MAXM) { meths[nmeths].cls = cls; meths[nmeths].name = name; meths[nmeths].sig = sig; meths[nmeths].fn = fn; meths[nmeths].is_static = is_static; nmeths++; }
}
typedef struct { const char *cls; char *name, *sig; JFn fn; int ret; } JMethod;   /* method ids handed to the library */
static JMethod *mids[2048]; static int nmids;
static JObj *classes[256]; static int nclasses;
static uint32_t find_class(const char *name) {
    for (int i = 0; i < nclasses; i++) if (!strcmp(classes[i]->cls, name)) return GADDR(classes[i]);
    JObj *c = new_jobj(J_CLASS, strdup(name)); c->global = 1;
    if (nclasses < 256) classes[nclasses++] = c;
    return GADDR(c);
}
static int ret_kind(const char *sig) { const char *r = strchr(sig, ')'); return r ? r[1] : 'V'; }
static uint32_t method_id(uint32_t cls, const char *name, const char *sig, int is_static) {
    const char *cn = cls ? jo(cls)->cls : "?";
    for (int i = 0; i < nmids; i++) if (mids[i]->cls == cn && !strcmp(mids[i]->name, name) && !strcmp(mids[i]->sig, sig)) return GADDR(mids[i]);
    JMethod *m = (JMethod *)calloc(1, sizeof *m); m->cls = cn; m->name = strdup(name); m->sig = strdup(sig); m->ret = ret_kind(sig);
    for (int i = 0; i < nmeths; i++)
        if (!strcmp(meths[i].cls, cn) && !strcmp(meths[i].name, name) && (!strcmp(meths[i].sig, sig) || !strcmp(meths[i].sig, "*"))) { m->fn = meths[i].fn; break; }
    if (!m->fn) host_log("JNI: no Java method %s.%s%s", cn, name, sig);
    if (nmids < 2048) mids[nmids++] = m;
    (void)is_static;
    return GADDR(m);
}

/* ---------------------------------------------------------------- argument reading */
typedef struct { uint32_t p; int dots; } Va;
static uint32_t va_w(Va *v) { uint32_t x = LD32(v->p); v->p += 4; return x; }
static void read_args(const char *sig, Va *v, JVal *out, int *n, int jvalues) {
    const char *p = sig + 1; *n = 0;
    while (*p && *p != ')' && *n < 16) {
        JVal *a = &out[(*n)++]; a->l = 0;
        char c = *p;
        if (jvalues) {                               /* jvalue[]: 8 bytes each */
            uint32_t lo = LD32(v->p), hi = LD32(v->p + 4); v->p += 8;
            if (c == 'J') a->l = r64(lo, hi); else if (c == 'D') a->d = r2d(lo, hi); else if (c == 'F') a->f = u2f(lo); else a->i = lo;
        } else if (c == 'J' || c == 'D' || c == 'F') {   /* varargs: float is promoted to double */
            v->p = (v->p + 7) & ~7u; uint32_t lo = va_w(v), hi = va_w(v);
            if (c == 'J') a->l = r64(lo, hi); else if (c == 'D') a->d = r2d(lo, hi); else a->f = (float)r2d(lo, hi);
        } else a->i = va_w(v);
        if (c == 'L') { while (*p && *p != ';') p++; }
        else if (c == '[') { while (*p == '[') p++; if (*p == 'L') while (*p && *p != ';') p++; }
        p++;
    }
}
static void invoke(JMethod *m, uint32_t self, JVal *a) {
    JVal r; r.l = 0;
    if (m && m->fn) m->fn(self, a, &r);
    if (!m) { cpu.r[0] = cpu.r[1] = 0; return; }
    if (m->ret == 'J') { cpu.r[0] = (uint32_t)r.l; cpu.r[1] = (uint32_t)((uint64_t)r.l >> 32); }
    else if (m->ret == 'D') { cpu.r[0] = d2lo(r.d); cpu.r[1] = d2hi(r.d); }
    else if (m->ret == 'F') cpu.r[0] = f2u(r.f);
    else if (m->ret == 'Z') cpu.r[0] = r.i ? 1 : 0;
    else cpu.r[0] = r.i;
}
static void call_with(uint32_t self, uint32_t mid, uint32_t va, int jvalues) {
    JMethod *m = (JMethod *)PTR(mid); JVal a[16]; int n; Va v = { va, 0 };
    if (!m) { cpu.r[0] = cpu.r[1] = 0; return; }
    read_args(m->sig, &v, a, &n, jvalues);
    invoke(m, self, a);
}
/* (env, obj_or_cls, mid, ...): the variadic words start at r3; spill r3 just below the stack arguments */
static void call_dots(void) {
    uint32_t self = ARG(1), mid = ARG(2);
    uint32_t tmp = cpu.r[13] - 4, save = LD32(tmp);
    ST32(tmp, cpu.r[3]); call_with(self, mid, tmp, 0); ST32(tmp, save);
}
static void call_v(void) { call_with(ARG(1), ARG(2), ARG(3), 0); }
static void call_a(void) { call_with(ARG(1), ARG(2), ARG(3), 1); }
/* CallNonvirtual: (env, obj, cls, mid, ...) */
static void callnv_dots(void) {
    uint32_t self = ARG(1), mid = ARG(3);
    JMethod *m = (JMethod *)PTR(mid); JVal a[16]; int n; Va v = { cpu.r[13], 0 };
    if (!m) { RET(0); return; }
    read_args(m->sig, &v, a, &n, 0); invoke(m, self, a);
}
static void callnv_v(void) { call_with(ARG(1), ARG(3), ARG(4), 0); }
static void callnv_a(void) { call_with(ARG(1), ARG(3), ARG(4), 1); }
/* NewObject: the constructor "<init>" is registered as a static-style function returning the new object */
static void new_obj_with(uint32_t cls, uint32_t mid, uint32_t va, int jvalues) {
    JMethod *m = (JMethod *)PTR(mid); JVal a[16]; int n; Va v = { va, 0 };
    if (!m) { RET(0); return; }
    read_args(m->sig, &v, a, &n, jvalues);
    JVal r; r.l = 0;
    if (m->fn) m->fn(cls, a, &r); else r.i = jni_obj(jo(cls)->cls, NULL);
    cpu.r[0] = r.i;
}
static void newobj_dots(void) { uint32_t tmp = cpu.r[13] - 4, save = LD32(tmp); ST32(tmp, cpu.r[3]); new_obj_with(ARG(1), ARG(2), tmp, 0); ST32(tmp, save); }
static void newobj_v(void) { new_obj_with(ARG(1), ARG(2), ARG(3), 0); }
static void newobj_a(void) { new_obj_with(ARG(1), ARG(2), ARG(3), 1); }

/* ---------------------------------------------------------------- fields: kept per object by name */
typedef struct { const char *cls; char *name, *sig; } JField;
static uint32_t field_id(uint32_t cls, const char *name, const char *sig) {
    JField *f = (JField *)calloc(1, sizeof *f); f->cls = cls ? jo(cls)->cls : "?"; f->name = strdup(name); f->sig = strdup(sig);
    host_log("JNI: field %s.%s %s", f->cls, name, sig);
    return GADDR(f);
}

/* ---------------------------------------------------------------- the JNIEnv functions */
#define SLOT(n) static void j_##n(void)
static void j_unimpl(int n) { host_log("JNI function %d not implemented", n); RET(0); }
SLOT(GetVersion) { RET(0x00010006); }
SLOT(FindClass) { RET(find_class((const char *)PTR(ARG(1)))); }
SLOT(GetSuperclass) { RET(find_class("java/lang/Object")); }
SLOT(IsAssignableFrom) { RET(1); }
SLOT(ExceptionOccurred) { RET(0); }
SLOT(ExceptionDescribe) { }
SLOT(ExceptionClear) { }
SLOT(ExceptionCheck) { RET(0); }
SLOT(Throw) { RET(0); }
SLOT(ThrowNew) { host_log("JNI ThrowNew %s", (const char *)PTR(ARG(2))); RET(0); }
SLOT(FatalError) { host_fatal("JNI fatal: %s", (const char *)PTR(ARG(1))); }
SLOT(PushLocalFrame) { RET(0); }
SLOT(PopLocalFrame) { RET(ARG(1)); }
SLOT(NewGlobalRef) { JObj *o = jo(ARG(1)); if (o) { o->global = 1; for (int i = 0; i < nlocals; i++) if (locals[i] == o) { locals[i] = locals[--nlocals]; break; } } RET(ARG(1)); }
SLOT(DeleteGlobalRef) { }
SLOT(DeleteLocalRef) { }
SLOT(IsSameObject) { RET(ARG(1) == ARG(2)); }
SLOT(NewLocalRef) { RET(ARG(1)); }
SLOT(EnsureLocalCapacity) { RET(0); }
SLOT(GetObjectClass) { JObj *o = jo(ARG(1)); RET(o ? find_class(o->cls) : 0); }
SLOT(IsInstanceOf) { JObj *o = jo(ARG(1)), *c = jo(ARG(2)); RET(o && c && !strcmp(o->cls, c->cls)); }
SLOT(GetMethodID) { RET(method_id(ARG(1), (const char *)PTR(ARG(2)), (const char *)PTR(ARG(3)), 0)); }
SLOT(GetStaticMethodID) { RET(method_id(ARG(1), (const char *)PTR(ARG(2)), (const char *)PTR(ARG(3)), 1)); }
SLOT(GetFieldID) { RET(field_id(ARG(1), (const char *)PTR(ARG(2)), (const char *)PTR(ARG(3)))); }
SLOT(GetStaticFieldID) { RET(field_id(ARG(1), (const char *)PTR(ARG(2)), (const char *)PTR(ARG(3)))); }
SLOT(GetField) { JField *f = (JField *)PTR(ARG(2)); JVal r; r.l = 0; if (!jni_get_field(ARG(1), f->name, &r)) host_log("JNI get field %s", f->name); cpu.r[0] = (uint32_t)r.l; cpu.r[1] = (uint32_t)((uint64_t)r.l >> 32); }
SLOT(SetField) { JField *f = (JField *)PTR(ARG(2)); host_log("JNI set field %s", f->name); }
SLOT(NewStringUTF) { RET(ARG(1) ? jni_string((const char *)PTR(ARG(1))) : 0); }
SLOT(GetStringUTFLength) { JObj *o = jo(ARG(1)); RET(o ? o->len : 0); }
SLOT(GetStringLength) { JObj *o = jo(ARG(1)); RET(o ? o->len : 0); }
SLOT(GetStringUTFChars) { if (ARG(2)) ST8(ARG(2), 0); JObj *o = jo(ARG(1)); RET(o && o->str ? GADDR(o->str) : 0); }
SLOT(ReleaseStringUTFChars) { }
SLOT(GetStringUTFRegion) { JObj *o = jo(ARG(1)); memcpy(PTR(ARG(4)), o->str + ARG(2), ARG(3)); ST8(ARG(4) + ARG(3), 0); }
SLOT(GetArrayLength) { JObj *o = jo(ARG(1)); RET(o ? o->len : 0); }
SLOT(NewObjectArray) { RET(jni_array(4, (int)ARG(1), NULL)); }
SLOT(GetObjectArrayElement) { JObj *o = jo(ARG(1)); RET(o && ARG(2) < (uint32_t)o->len ? ((uint32_t *)o->data)[ARG(2)] : 0); }
SLOT(SetObjectArrayElement) { JObj *o = jo(ARG(1)); if (o && ARG(2) < (uint32_t)o->len) ((uint32_t *)o->data)[ARG(2)] = ARG(3); }
static const int esz[8] = { 1, 1, 2, 2, 4, 8, 4, 8 };   /* boolean byte char short int long float double */
static void new_arr(int k) { RET(jni_array(esz[k], (int)ARG(1), NULL)); }
static void get_elems(void) { if (ARG(2)) ST8(ARG(2), 0); JObj *o = jo(ARG(1)); RET(o ? GADDR(o->data) : 0); }
static void rel_elems(void) { }
static void get_region(void) { JObj *o = jo(ARG(1)); if (o) memcpy(PTR(ARG(4)), o->data + ARG(2) * o->elem, ARG(3) * o->elem); }
static void set_region(void) { JObj *o = jo(ARG(1)); if (o) memcpy(o->data + ARG(2) * o->elem, PTR(ARG(4)), ARG(3) * o->elem); }
#define NA(k) static void j_new_arr##k(void) { new_arr(k); }
NA(0) NA(1) NA(2) NA(3) NA(4) NA(5) NA(6) NA(7)
SLOT(RegisterNatives) { RET(0); }
SLOT(MonitorEnter) { RET(0); }
SLOT(MonitorExit) { RET(0); }
static uint32_t env_ptr, vm_ptr, env_table[240], vm_table[8];
SLOT(GetJavaVM) { ST32(ARG(1), vm_ptr); RET(0); }
SLOT(GetObjectRefType) { RET(1); }
static void vm_GetEnv(void) { ST32(ARG(1), env_ptr); RET(0); }
static void vm_Attach(void) { ST32(ARG(1), env_ptr); RET(0); }
static void vm_Detach(void) { RET(0); }
static void vm_unimpl(void) { host_log("JavaVM function not implemented"); RET(0); }

#define UNIMPL_N(n) static void ju_##n(void) { j_unimpl(n); }
#define U10(a) UNIMPL_N(a##0) UNIMPL_N(a##1) UNIMPL_N(a##2) UNIMPL_N(a##3) UNIMPL_N(a##4) UNIMPL_N(a##5) UNIMPL_N(a##6) UNIMPL_N(a##7) UNIMPL_N(a##8) UNIMPL_N(a##9)
UNIMPL_N(0) UNIMPL_N(1) UNIMPL_N(2) UNIMPL_N(3) UNIMPL_N(4) UNIMPL_N(5) UNIMPL_N(6) UNIMPL_N(7) UNIMPL_N(8) UNIMPL_N(9)
U10(1) U10(2) U10(3) U10(4) U10(5) U10(6) U10(7) U10(8) U10(9) U10(10) U10(11) U10(12) U10(13) U10(14) U10(15) U10(16) U10(17)
U10(18) U10(19) U10(20) U10(21) U10(22) U10(23)
#define R10(a) ju_##a##0, ju_##a##1, ju_##a##2, ju_##a##3, ju_##a##4, ju_##a##5, ju_##a##6, ju_##a##7, ju_##a##8, ju_##a##9
static HostFn unimpl_fns[240] = { ju_0, ju_1, ju_2, ju_3, ju_4, ju_5, ju_6, ju_7, ju_8, ju_9, R10(1), R10(2), R10(3), R10(4), R10(5),
    R10(6), R10(7), R10(8), R10(9), R10(10), R10(11), R10(12), R10(13), R10(14), R10(15), R10(16), R10(17), R10(18), R10(19), R10(20),
    R10(21), R10(22), R10(23) };

uint32_t jni_env_addr(void) { return env_ptr; }
uint32_t jni_vm_addr(void) { return vm_ptr; }

void jni_init(void) {
    for (int i = 0; i < 240; i++) env_table[i] = host_addr(unimpl_fns[i], "jni");
    #define SET(i, f) env_table[i] = host_addr(j_##f, #f)
    #define SETF(i, f) env_table[i] = host_addr(f, #f)
    SET(4, GetVersion); SET(6, FindClass); SET(10, GetSuperclass); SET(11, IsAssignableFrom); SET(13, Throw); SET(14, ThrowNew);
    SET(15, ExceptionOccurred); SET(16, ExceptionDescribe); SET(17, ExceptionClear); SET(18, FatalError);
    SET(19, PushLocalFrame); SET(20, PopLocalFrame); SET(21, NewGlobalRef); SET(22, DeleteGlobalRef); SET(23, DeleteLocalRef);
    SET(24, IsSameObject); SET(25, NewLocalRef); SET(26, EnsureLocalCapacity);
    SETF(28, newobj_dots); SETF(29, newobj_v); SETF(30, newobj_a);
    SET(31, GetObjectClass); SET(32, IsInstanceOf); SET(33, GetMethodID);
    for (int i = 34; i <= 63; i++) { int k = (i - 34) % 3; env_table[i] = host_addr(k == 0 ? call_dots : k == 1 ? call_v : call_a, "Call"); }
    for (int i = 64; i <= 93; i++) { int k = (i - 64) % 3; env_table[i] = host_addr(k == 0 ? callnv_dots : k == 1 ? callnv_v : callnv_a, "CallNonvirtual"); }
    SET(94, GetFieldID); for (int i = 95; i <= 103; i++) SET(i, GetField); for (int i = 104; i <= 112; i++) SET(i, SetField);
    SET(113, GetStaticMethodID);
    for (int i = 114; i <= 143; i++) { int k = (i - 114) % 3; env_table[i] = host_addr(k == 0 ? call_dots : k == 1 ? call_v : call_a, "CallStatic"); }
    SET(144, GetStaticFieldID); for (int i = 145; i <= 153; i++) SET(i, GetField); for (int i = 154; i <= 162; i++) SET(i, SetField);
    SET(164, GetStringLength); SET(167, NewStringUTF); SET(168, GetStringUTFLength); SET(169, GetStringUTFChars); SET(170, ReleaseStringUTFChars);
    SET(171, GetArrayLength); SET(172, NewObjectArray); SET(173, GetObjectArrayElement); SET(174, SetObjectArrayElement);
    SET(175, new_arr0); SET(176, new_arr1); SET(177, new_arr2); SET(178, new_arr3); SET(179, new_arr4); SET(180, new_arr5); SET(181, new_arr6); SET(182, new_arr7);
    for (int i = 183; i <= 190; i++) SETF(i, get_elems);
    for (int i = 191; i <= 198; i++) SETF(i, rel_elems);
    for (int i = 199; i <= 206; i++) SETF(i, get_region);
    for (int i = 207; i <= 214; i++) SETF(i, set_region);
    SET(215, RegisterNatives); SET(217, MonitorEnter); SET(218, MonitorExit); SET(219, GetJavaVM); SET(221, GetStringUTFRegion);
    SETF(222, get_elems); SETF(223, rel_elems); SET(226, NewGlobalRef); SET(227, DeleteGlobalRef); SET(228, ExceptionCheck); SET(232, GetObjectRefType);
    env_ptr = GADDR(malloc(4)); ST32(env_ptr, GADDR(env_table));
    for (int i = 0; i < 8; i++) vm_table[i] = host_addr(vm_unimpl, "jvm");
    vm_table[4] = host_addr(vm_Attach, "AttachCurrentThread"); vm_table[5] = host_addr(vm_Detach, "DetachCurrentThread");
    vm_table[6] = host_addr(vm_GetEnv, "GetEnv"); vm_table[7] = host_addr(vm_Attach, "AttachCurrentThreadAsDaemon");
    vm_ptr = GADDR(malloc(4)); ST32(vm_ptr, GADDR(vm_table));
}
