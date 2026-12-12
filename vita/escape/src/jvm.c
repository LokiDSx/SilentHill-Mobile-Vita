/* VM core: jar reading, class loading, objects, garbage collection, bytecode interpreter. */
#include "jvm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

/* zlib inflate comes from stb_image (compiled in the engine) */
char *midp_inflate(const char *buf, int len, int *outlen);

static void log_stderr(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
void (*vm_log)(const char *fmt, ...) = log_stderr;
const char *(*vm_translate)(const uint16_t *s, int n, int *outlen) = NULL;
void (*vm_patch)(Class *c) = NULL;
uint32_t vm_now;
Thread *vm_threads[8]; int vm_nthreads;

/* ------------------------------------------------------------------ jar */
typedef struct { char *name; uint32_t off, csize, usize; uint16_t method; uint8_t *data; } JarEnt;
static uint8_t *jar; static long jar_len; static JarEnt *ents; static int nents;
static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16le(const uint8_t *p) { return p[0] | (p[1] << 8); }

int vm_open_jar(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    fseek(f, 0, SEEK_END); jar_len = ftell(f); fseek(f, 0, SEEK_SET);
    jar = (uint8_t *)malloc(jar_len);
    if (fread(jar, 1, jar_len, f) != (size_t)jar_len) { fclose(f); return -1; }
    fclose(f);
    long eocd = -1;
    for (long p = jar_len - 22; p >= 0 && p > jar_len - 70000; p--) if (rd32(jar + p) == 0x06054b50) { eocd = p; break; }
    if (eocd < 0) return -2;
    int n = rd16le(jar + eocd + 10); uint32_t cd = rd32(jar + eocd + 16);
    ents = (JarEnt *)calloc(n, sizeof(JarEnt));
    const uint8_t *p = jar + cd;
    for (int i = 0; i < n && p + 46 <= jar + jar_len; i++) {
        if (rd32(p) != 0x02014b50) break;
        int nl = rd16le(p + 28), xl = rd16le(p + 30), cl = rd16le(p + 32);
        JarEnt *e = &ents[nents++];
        e->method = rd16le(p + 10); e->csize = rd32(p + 20); e->usize = rd32(p + 24); e->off = rd32(p + 42);
        e->name = (char *)malloc(nl + 1); memcpy(e->name, p + 46, nl); e->name[nl] = 0;
        p += 46 + nl + xl + cl;
    }
    return 0;
}
const uint8_t *vm_resource(const char *name, int *len) {
    while (*name == '/') name++;
    for (int i = 0; i < nents; i++) {
        JarEnt *e = &ents[i];
        if (strcmp(e->name, name)) continue;
        if (!e->data) {
            const uint8_t *lh = jar + e->off;
            if (rd32(lh) != 0x04034b50) return NULL;
            const uint8_t *d = lh + 30 + rd16le(lh + 26) + rd16le(lh + 28);
            if (e->method == 0) { e->data = (uint8_t *)malloc(e->usize + 1); memcpy(e->data, d, e->usize); }
            else if (e->method == 8) {
                int ol = 0; e->data = (uint8_t *)midp_inflate((const char *)d, (int)e->csize, &ol);
                if (!e->data) return NULL;
                e->usize = ol;
            } else return NULL;
        }
        if (len) *len = (int)e->usize;
        return e->data;
    }
    return NULL;
}

/* ------------------------------------------------------------------ objects + gc */
static Obj *heap; static size_t heap_bytes, heap_since_gc;
#define HSET 65536
static Obj **objset; static int objset_n, objset_cap;      /* open addressing set of live objects */
static uint32_t phash(const void *p) { uintptr_t x = (uintptr_t)p; x ^= x >> 17; x *= 0xed5ad4bbu; x ^= x >> 11; return (uint32_t)x; }
static void set_grow(void);
static void set_add(Obj *o) {
    if (objset_n * 2 >= objset_cap) set_grow();
    uint32_t h = phash(o) & (objset_cap - 1);
    while (objset[h] && objset[h] != (Obj *)1) h = (h + 1) & (objset_cap - 1);
    objset[h] = o; objset_n++;
}
static int set_has(const void *o) {
    if (!objset_cap || !o) return 0;
    uint32_t h = phash(o) & (objset_cap - 1);
    while (objset[h]) { if (objset[h] == o) return 1; h = (h + 1) & (objset_cap - 1); }
    return 0;
}
static void set_grow(void) {
    Obj **old = objset; int oc = objset_cap;
    objset_cap = oc ? oc * 2 : HSET; objset = (Obj **)calloc(objset_cap, sizeof(Obj *)); objset_n = 0;
    for (int i = 0; i < oc; i++) if (old[i] && old[i] != (Obj *)1) set_add(old[i]);
    free(old);
}
static Obj *alloc_obj(Class *c, int kind, size_t payload) {
    Obj *o = (Obj *)calloc(1, sizeof(Obj) + payload);
    if (!o) { vm_log("out of memory"); exit(1); }
    o->cls = c; o->kind = (uint8_t)kind; o->gc_next = heap; heap = o;
    heap_bytes += sizeof(Obj) + payload; heap_since_gc += sizeof(Obj) + payload;
    set_add(o);
    return o;
}
Obj *vm_new(Class *c) { return alloc_obj(c, K_INST, sizeof(Val) * (size_t)(c->ninst > 0 ? c->ninst : 0)); }
static const int elsize[] = { 0, 1, 1, 2, 2, 4, 8, sizeof(Obj *), 2 };
static Class *arr_class;
Obj *vm_new_array(int kind, int n, Class *elem) {
    (void)elem;
    if (!arr_class) arr_class = vm_class("[");
    Obj *o = alloc_obj(arr_class, kind, (size_t)elsize[kind] * (n > 0 ? n : 0) + 8);
    o->len = n; return o;
}
static Class *str_class;
Obj *vm_str(const uint16_t *s, int n) {
    if (!str_class) str_class = vm_class("java/lang/String");
    Obj *o = alloc_obj(str_class, K_STR, 0);
    o->nat = malloc((size_t)n * 2 + 2); o->len = n; if (n) memcpy(o->nat, s, (size_t)n * 2);
    return o;
}
Obj *vm_str_utf8(const char *s) {
    int n = (int)strlen(s); uint16_t *b = (uint16_t *)malloc((n + 1) * 2); int k = 0;
    const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        uint32_t c = *p++;
        if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = ((c & 31) << 6) | (p[0] & 63); p++; }
        b[k++] = (uint16_t)c;
    }
    Obj *o = vm_str(b, k); free(b); return o;
}
char *vm_str_to_utf8(Obj *s) {
    if (!s) return strdup("null");
    char *o = (char *)malloc((size_t)s->len * 3 + 1); int k = 0;
    for (int i = 0; i < s->len; i++) {
        uint16_t c = STR_C(s)[i];
        if (c < 0x80 && c) o[k++] = (char)c;
        else if (c < 0x800) { o[k++] = (char)(0xC0 | (c >> 6)); o[k++] = (char)(0x80 | (c & 63)); }
        else { o[k++] = (char)(0xE0 | (c >> 12)); o[k++] = (char)(0x80 | ((c >> 6) & 63)); o[k++] = (char)(0x80 | (c & 63)); }
    }
    o[k] = 0; return o;
}

static Class *classes;
static Obj **gc_extra; static int ngc_extra, cgc_extra;      /* permanent roots (interned strings, class objects) */
void vm_root(Obj *o);
static void root_add(Obj *o) { if (ngc_extra == cgc_extra) { cgc_extra = cgc_extra ? cgc_extra * 2 : 256; gc_extra = (Obj **)realloc(gc_extra, cgc_extra * sizeof(Obj *)); } gc_extra[ngc_extra++] = o; }

void vm_root(Obj *o) { root_add(o); }
static Obj **mstack; static int msp, mcap;
static void mark(Obj *o) {
    if (!o || o->mark) return;
    o->mark = 1;
    if (msp == mcap) { mcap = mcap ? mcap * 2 : 4096; mstack = (Obj **)realloc(mstack, mcap * sizeof(Obj *)); }
    mstack[msp++] = o;
}
void vm_mark_ref(Obj *o) { if (set_has(o)) mark(o); }
static void mark_val_conservative(Val v) { if (set_has(v.a)) mark(v.a); }
void vm_gc(void) {
    for (Class *c = classes; c; c = c->next) {
        if (c->class_obj) mark(c->class_obj);
        for (int i = 0; i < c->nfields; i++) if (c->fields[i].is_static && c->fields[i].is_ref) mark(c->statics[c->fields[i].slot].a);
    }
    for (int i = 0; i < ngc_extra; i++) mark(gc_extra[i]);
    for (int k = 0; k < vm_nthreads; k++) {
        Thread *t = vm_threads[k]; if (!t) continue;
        if (t->thread_obj) mark(t->thread_obj);
        if (t->exc) mark(t->exc);
        Val *top = t->depth ? t->frames[t->depth - 1].sp : t->stack;
        for (Val *v = t->stack; v < top + 4 && v < t->stack + STACKVALS; v++) mark_val_conservative(*v);
    }
    midp_roots();
    while (msp) {
        Obj *o = mstack[--msp];
        if (o->kind == K_ARR_A) { for (int i = 0; i < o->len; i++) if (ARR_A(o)[i]) mark(ARR_A(o)[i]); }
        else if (o->kind == K_INST) {
            for (Class *c = o->cls; c; c = c->super)
                for (int i = 0; i < c->nfields; i++) if (!c->fields[i].is_static && c->fields[i].is_ref) mark(o->f[c->fields[i].slot].a);
            if (o->nat) midp_mark(o);
        }
    }
    Obj **pp = &heap; size_t live = 0;
    memset(objset, 0, objset_cap * sizeof(Obj *)); objset_n = 0;
    while (*pp) {
        Obj *o = *pp;
        if (!o->mark) {
            *pp = o->gc_next;
            if (o->kind == K_STR) free(o->nat); else if (o->nat) midp_free(o);
            free(o);
        } else {
            o->mark = 0; live++; set_add(o); pp = &o->gc_next;
        }
    }
    heap_since_gc = 0; (void)live;
}

/* ------------------------------------------------------------------ class loading */
static const char *lib_super(const char *n) {
    static const char *map[][2] = {
        { "java/lang/Object", NULL },
        { "java/lang/Throwable", "java/lang/Object" }, { "java/lang/Exception", "java/lang/Throwable" },
        { "java/lang/Error", "java/lang/Throwable" },
        { "java/lang/RuntimeException", "java/lang/Exception" }, { "java/io/IOException", "java/lang/Exception" },
        { "java/io/InterruptedIOException", "java/io/IOException" },
        { "java/lang/InterruptedException", "java/lang/Exception" },
        { "java/lang/NullPointerException", "java/lang/RuntimeException" },
        { "java/lang/ArithmeticException", "java/lang/RuntimeException" },
        { "java/lang/ArrayIndexOutOfBoundsException", "java/lang/IndexOutOfBoundsException" },
        { "java/lang/StringIndexOutOfBoundsException", "java/lang/IndexOutOfBoundsException" },
        { "java/lang/IndexOutOfBoundsException", "java/lang/RuntimeException" },
        { "java/lang/ClassCastException", "java/lang/RuntimeException" },
        { "java/lang/NegativeArraySizeException", "java/lang/RuntimeException" },
        { "java/lang/IllegalArgumentException", "java/lang/RuntimeException" },
        { "java/lang/NumberFormatException", "java/lang/IllegalArgumentException" },
        { "java/lang/OutOfMemoryError", "java/lang/Error" },
        { "javax/microedition/rms/RecordStoreException", "java/lang/Exception" },
        { "javax/microedition/rms/RecordStoreNotFoundException", "javax/microedition/rms/RecordStoreException" },
        { "javax/microedition/rms/InvalidRecordIDException", "javax/microedition/rms/RecordStoreException" },
        { "javax/microedition/midlet/MIDletStateChangeException", "java/lang/Exception" },
        { "javax/microedition/lcdui/Canvas", "javax/microedition/lcdui/Displayable" },
        { "javax/microedition/lcdui/Displayable", "java/lang/Object" },
        { "java/io/DataInputStream", "java/io/InputStream" },
        { "java/io/ByteArrayInputStream", "java/io/InputStream" },
        { "java/io/InputStreamReader", "java/io/Reader" },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) if (!strcmp(map[i][0], n)) return map[i][1];
    return "java/lang/Object";
}
static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static char *utf8dup_mod(const uint8_t *p, int n) {     /* modified UTF-8: keep as UTF-8, map C0 80 -> 0 */
    char *s = (char *)malloc(n + 1); memcpy(s, p, n); s[n] = 0; return s;
}
static int count_args(const char *d) {
    int n = 0; d++;
    while (*d && *d != ')') {
        if (*d == 'J' || *d == 'D') { n += 2; d++; }
        else if (*d == 'L') { n++; while (*d != ';') d++; d++; }
        else if (*d == '[') { while (*d == '[') d++; if (*d == 'L') { while (*d != ';') d++; } d++; n++; }
        else { n++; d++; }
    }
    return n;
}
static int ret_kind(const char *d) { const char *r = strchr(d, ')') + 1; return *r == 'V' ? 0 : (*r == 'J' || *r == 'D') ? 2 : 1; }

static Class *parse_class(const uint8_t *b, int len) {
    (void)len;
    if (be32(b) != 0xCAFEBABE) return NULL;
    Class *c = (Class *)calloc(1, sizeof(Class));
    int p = 8; c->cpn = be16(b + p); p += 2;
    c->cp = (CPEntry *)calloc(c->cpn, sizeof(CPEntry));
    for (int i = 1; i < c->cpn; i++) {
        CPEntry *e = &c->cp[i]; e->tag = b[p++];
        switch (e->tag) {
        case 1: { int n = be16(b + p); e->utf = utf8dup_mod(b + p + 2, n); p += 2 + n; break; }
        case 3: case 4: e->i = (int32_t)be32(b + p); p += 4; break;
        case 5: case 6: e->l = ((int64_t)be32(b + p) << 32) | be32(b + p + 4); p += 8; i++; break;
        case 7: case 8: case 16: e->r.a = be16(b + p); p += 2; break;
        case 9: case 10: case 11: case 12: case 18: e->r.a = be16(b + p); e->r.b = be16(b + p + 2); p += 4; break;
        case 15: p += 3; break;
        default: vm_log("bad constant pool tag %d", e->tag); return NULL;
        }
    }
    p += 2;
    c->name = strdup(c->cp[c->cp[be16(b + p)].r.a].utf); p += 2;
    int sup = be16(b + p); p += 2;
    c->super_name = sup ? strdup(c->cp[c->cp[sup].r.a].utf) : NULL;
    c->nifaces = be16(b + p); p += 2;
    c->ifaces = (char **)calloc(c->nifaces + 1, sizeof(char *));
    for (int i = 0; i < c->nifaces; i++) { c->ifaces[i] = c->cp[c->cp[be16(b + p)].r.a].utf; p += 2; }
    c->nfields = be16(b + p); p += 2;
    c->fields = (Field *)calloc(c->nfields + 1, sizeof(Field));
    for (int i = 0; i < c->nfields; i++) {
        Field *f = &c->fields[i];
        int fl = be16(b + p); f->name = c->cp[be16(b + p + 2)].utf; f->desc = c->cp[be16(b + p + 4)].utf;
        f->is_static = (fl & 8) != 0; f->is_ref = f->desc[0] == 'L' || f->desc[0] == '[';
        int na = be16(b + p + 6); p += 8;
        for (int k = 0; k < na; k++) p += 6 + (int)be32(b + p + 2);
    }
    c->nmethods = be16(b + p); p += 2;
    c->methods = (Method *)calloc(c->nmethods + 1, sizeof(Method));
    for (int i = 0; i < c->nmethods; i++) {
        Method *m = &c->methods[i]; m->cls = c;
        m->flags = be16(b + p); m->name = c->cp[be16(b + p + 2)].utf; m->desc = c->cp[be16(b + p + 4)].utf;
        int na = be16(b + p + 6); p += 8;
        for (int k = 0; k < na; k++) {
            const char *an = c->cp[be16(b + p)].utf; uint32_t al = be32(b + p + 2);
            if (!strcmp(an, "Code")) {
                const uint8_t *q = b + p + 6;
                m->max_stack = be16(q); m->max_locals = be16(q + 2); m->code_len = (int)be32(q + 4);
                m->code = (uint8_t *)malloc(m->code_len); memcpy(m->code, q + 8, m->code_len);
                const uint8_t *x = q + 8 + m->code_len; m->nexc = be16(x); x += 2;
                m->exc = (ExcEntry *)calloc(m->nexc + 1, sizeof(ExcEntry));
                for (int e = 0; e < m->nexc; e++) { m->exc[e].start = be16(x); m->exc[e].end = be16(x + 2); m->exc[e].handler = be16(x + 4); m->exc[e].type = be16(x + 6); x += 8; }
            }
            p += 6 + (int)al;
        }
        m->nargs = count_args(m->desc) + ((m->flags & 8) ? 0 : 1);
        m->ret = ret_kind(m->desc);
    }
    return c;
}

Class *vm_class(const char *name) {
    for (Class *c = classes; c; c = c->next) if (!strcmp(c->name, name)) return c;
    Class *c = NULL;
    if (name[0] != '[') {
        char path[256]; snprintf(path, sizeof path, "%s.class", name);
        int len; const uint8_t *b = vm_resource(path, &len);
        if (b) c = parse_class(b, len);
        if (c && vm_patch) vm_patch(c);
    }
    if (!c) {                                  /* library or array class */
        c = (Class *)calloc(1, sizeof(Class));
        c->name = strdup(name); c->is_lib = 1; c->init_state = 2;
        const char *s = name[0] == '[' ? "java/lang/Object" : lib_super(name);
        c->super_name = s ? strdup(s) : NULL;
    }
    c->next = classes; classes = c;
    c->super = c->super_name ? vm_class(c->super_name) : NULL;
    int slot = c->super ? c->super->ninst : 0, sslot = 0;
    for (int i = 0; i < c->nfields; i++) {
        Field *f = &c->fields[i];
        if (f->is_static) { f->slot = sslot; sslot += (f->desc[0] == 'J' || f->desc[0] == 'D') ? 2 : 1; }
        else { f->slot = slot; slot += (f->desc[0] == 'J' || f->desc[0] == 'D') ? 2 : 1; }
    }
    c->ninst = slot;
    c->statics = (Val *)calloc(sslot + 1, sizeof(Val));
    return c;
}

int vm_instanceof(Class *c, const char *name) {
    for (; c; c = c->super) {
        if (!strcmp(c->name, name)) return 1;
        for (int i = 0; i < c->nifaces; i++) {
            if (!strcmp(c->ifaces[i], name)) return 1;
            Class *ic = vm_class(c->ifaces[i]);
            if (ic && !ic->is_lib && vm_instanceof(ic, name)) return 1;
        }
    }
    return 0;
}

typedef struct NatMethod { Method m; struct NatMethod *next; } NatMethod;
static NatMethod *natives;

/* forget the running program so the same jar can be started again (PC launcher: the game's Exit).
   Objects and threads are freed; loaded classes are simply dropped. */
void vm_reset(void) {
    while (heap) { Obj *o = heap; heap = o->gc_next; if (o->kind == K_STR) free(o->nat); else if (o->nat) midp_free(o); free(o); }
    heap_bytes = heap_since_gc = 0;
    free(objset); objset = NULL; objset_n = objset_cap = 0;
    for (int i = 0; i < vm_nthreads; i++) { free(vm_threads[i]); vm_threads[i] = NULL; }
    vm_nthreads = 0;
    classes = NULL; arr_class = str_class = NULL; natives = NULL;
    ngc_extra = 0; msp = 0;
    free(jar); jar = NULL; jar_len = 0; ents = NULL; nents = 0;
}
Method *vm_find_method(Class *c, const char *name, const char *desc) {
    for (; c; c = c->super) {
        for (int i = 0; i < c->nmethods; i++) {
            Method *m = &c->methods[i];
            if (!strcmp(m->name, name) && !strcmp(m->desc, desc) && (m->code || m->fn)) return m;
        }
        if (c->is_lib) {
            for (NatMethod *nm = natives; nm; nm = nm->next)
                if (nm->m.cls == c && !strcmp(nm->m.name, name) && !strcmp(nm->m.desc, desc)) return &nm->m;
            NativeFn fn = midp_native(c->name, name, desc);
            if (fn) {                          /* each native gets its own allocation: cached pointers stay valid */
                NatMethod *nm = (NatMethod *)calloc(1, sizeof *nm);
                Method *m = &nm->m;
                m->name = strdup(name); m->desc = strdup(desc); m->cls = c; m->fn = fn;
                m->nargs = count_args(desc) + 1;   /* corrected for statics by the caller */
                m->ret = ret_kind(desc);
                nm->next = natives; natives = nm;
                return m;
            }
        }
    }
    return NULL;
}

Obj *vm_class_obj(Class *k) {                  /* java.lang.Class instances carry no data here (resources are global) */
    if (!k->class_obj) k->class_obj = vm_new(vm_class("java/lang/Class"));
    return k->class_obj;
}

/* ------------------------------------------------------------------ exceptions */
void vm_throw(Thread *t, const char *cls, const char *msg) {
    Class *c = vm_class(cls);
    Obj *o = vm_new(c);
    if (msg) { o->nat = strdup(msg); }
    t->exc = o;
}

/* ------------------------------------------------------------------ interpreter */
Thread *vm_thread_new(void) {
    Thread *t = (Thread *)calloc(1, sizeof(Thread));
    if (vm_nthreads < 8) vm_threads[vm_nthreads++] = t;
    return t;
}

static int class_init(Thread *t, Class *c);

int vm_push_frame(Thread *t, Method *m, Val *args_at) {
    if (t->depth >= MAXFRAMES) { vm_throw(t, "java/lang/StackOverflowError", NULL); return N_THROW; }
    Frame *f = &t->frames[t->depth++];
    f->m = m; f->pc = 0; f->ipc = 0; f->locals = args_at;
    f->sp = args_at + m->max_locals;
    if (f->sp + m->max_stack + 8 >= t->stack + STACKVALS) { t->depth--; vm_throw(t, "java/lang/StackOverflowError", NULL); return N_THROW; }
    for (Val *v = args_at + m->nargs; v < f->sp; v++) v->l = 0;
    return N_INVOKED;
}

/* invoke with args already sitting at `args` (on the caller's operand stack) */
int vm_invoke(Thread *t, Method *m, Val *args) {
    if (m->fn) {
        Val ret; ret.l = 0;
        int r = m->fn(t, args, &ret);
        if (r == N_OK || r == N_YIELD) {
            Frame *cf = t->depth ? &t->frames[t->depth - 1] : NULL;
            if (cf) {
                cf->sp = args;
                if (m->ret == 1) *cf->sp++ = ret;
                else if (m->ret == 2) { *cf->sp++ = ret; cf->sp->l = 0; cf->sp++; }
            }
        } else if (r == N_INVOKED) {
            /* the native pushed a frame for a Java call; nothing is returned to the caller here */
        }
        return r;
    }
    if (!m->code) { vm_throw(t, "java/lang/AbstractMethodError", m->name); return N_THROW; }
    return vm_push_frame(t, m, args);
}

static int find_handler(Thread *t, int base) {
    while (t->depth > base) {
        Frame *f = &t->frames[t->depth - 1];
        Method *m = f->m;
        if (m->code) {
            for (int i = 0; i < m->nexc; i++) {
                ExcEntry *e = &m->exc[i];
                if (f->ipc < e->start || f->ipc >= e->end) continue;
                if (e->type) {
                    const char *cn = m->cls->cp[m->cls->cp[e->type].r.a].utf;
                    if (!vm_instanceof(t->exc->cls, cn)) continue;
                }
                f->sp = f->locals + m->max_locals;
                (f->sp++)->a = t->exc; t->exc = NULL;
                f->pc = e->handler;
                return 1;
            }
        }
        t->depth--;
    }
    return 0;
}

static Obj *ldc_string(Class *c, int idx) {
    CPEntry *e = &c->cp[idx];
    if (e->res) return (Obj *)e->res;
    const char *u = c->cp[e->r.a].utf;
    /* decode modified UTF-8 into UTF-16 */
    int n = (int)strlen(u); uint16_t *b = (uint16_t *)malloc((n + 1) * 2); int k = 0;
    const uint8_t *p = (const uint8_t *)u;
    while (*p) {
        uint32_t ch = *p++;
        if ((ch & 0xF0) == 0xE0) { ch = ((ch & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        else if ((ch & 0xE0) == 0xC0) { ch = ((ch & 31) << 6) | (p[0] & 63); p++; }
        b[k++] = (uint16_t)ch;
    }
    Obj *o = NULL;
    if (vm_translate) {
        int ol = 0; const char *tr = vm_translate(b, k, &ol);
        if (tr) o = vm_str_utf8(tr);
    }
    if (!o) o = vm_str(b, k);
    free(b);
    root_add(o); e->res = o;
    return o;
}

typedef struct { Class *cls; Field *f; } FieldRef;
static FieldRef *resolve_field(Class *c, int idx) {
    CPEntry *e = &c->cp[idx];
    if (e->res) return (FieldRef *)e->res;
    const char *cn = c->cp[c->cp[e->r.a].r.a].utf;
    CPEntry *nt = &c->cp[e->r.b];
    const char *fn = c->cp[nt->r.a].utf, *fd = c->cp[nt->r.b].utf;
    for (Class *k = vm_class(cn); k; k = k->super)
        for (int i = 0; i < k->nfields; i++)
            if (!strcmp(k->fields[i].name, fn) && !strcmp(k->fields[i].desc, fd)) {
                FieldRef *r = (FieldRef *)malloc(sizeof *r); r->cls = k; r->f = &k->fields[i];
                e->res = r; return r;
            }
    Class *lc = vm_class(cn);
    if (lc->is_lib) {                           /* synthesize a library static (e.g. System.out) */
        lc->fields = (Field *)realloc(lc->fields, (lc->nfields + 1) * sizeof(Field));
        Field *nf = &lc->fields[lc->nfields++]; memset(nf, 0, sizeof *nf);
        nf->name = strdup(fn); nf->desc = strdup(fd); nf->is_static = 1; nf->is_ref = fd[0] == 'L' || fd[0] == '[';
        nf->slot = lc->nfields;
        lc->statics = (Val *)realloc(lc->statics, (lc->nfields + 2) * sizeof(Val));
        lc->statics[nf->slot].l = 0;
        midp_static(cn, fn, &lc->statics[nf->slot]);
        FieldRef *r = (FieldRef *)malloc(sizeof *r); r->cls = lc; r->f = nf; e->res = r; return r;
    }
    vm_log("field not found: %s.%s %s", cn, fn, fd);
    return NULL;
}
typedef struct { Class *cls; const char *name, *desc; Method *m; int nargs; } MethodRef;
static MethodRef *resolve_mref(Class *c, int idx, int is_static) {
    CPEntry *e = &c->cp[idx];
    if (e->res) return (MethodRef *)e->res;
    MethodRef *r = (MethodRef *)calloc(1, sizeof *r);
    const char *cn = c->cp[c->cp[e->r.a].r.a].utf;
    CPEntry *nt = &c->cp[e->r.b];
    r->cls = vm_class(cn); r->name = c->cp[nt->r.a].utf; r->desc = c->cp[nt->r.b].utf;
    r->nargs = count_args(r->desc) + (is_static ? 0 : 1);
    e->res = r;
    return r;
}

static int class_init(Thread *t, Class *c) {
    if (c->init_state) return N_OK;
    c->init_state = 1;
    if (c->super && !c->super->init_state) class_init(t, c->super);
    for (int i = 0; i < c->nmethods; i++) if (!strcmp(c->methods[i].name, "<clinit>")) {
        Val dummy; int r = vm_call_sync(t, &c->methods[i], NULL, &dummy);
        if (r == N_THROW) { c->init_state = 2; return N_THROW; }
    }
    c->init_state = 2;
    return N_OK;
}

#define THROW(cls) do { vm_throw(t, cls, NULL); goto handle_exc; } while (0)
#define NULLCHK(o) do { if (!(o)) { if (getenv("VMDBG")) fprintf(stderr, "NPE at line %d op %02x\n", __LINE__, op); THROW("java/lang/NullPointerException"); } } while (0)
#define BOUNDS(o, i) do { if ((uint32_t)(i) >= (uint32_t)(o)->len) THROW("java/lang/ArrayIndexOutOfBoundsException"); } while (0)

/* Run thread t until its frame depth drops to `base`, it sleeps, or it ends.
 * Returns N_OK (returned to base), N_YIELD, N_THROW (uncaught), N_EXIT. */
static int exec(Thread *t, int base, Val *retval) {
    while (t->depth > base) {
        Frame *f = &t->frames[t->depth - 1];
        Method *m = f->m; Class *C = m->cls;
        uint8_t *code = m->code;
        Val *sp = f->sp, *lv = f->locals;
        int pc = f->pc;
        for (;;) {
            f->ipc = pc;
            uint8_t op = code[pc++];
#ifdef VM_TRACE
            if (getenv("VMTRACE") && !strcmp(m->name, getenv("VMTRACE"))) fprintf(stderr, "%s.%s pc %d op %02x sp %d\n", C->name, m->name, f->ipc, op, (int)(sp - t->stack));
#endif
            switch (op) {
            case 0x00: break;
            case 0x01: (sp++)->a = NULL; break;
            case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: (sp++)->i = op - 3; break;
            case 0x09: case 0x0a: sp->l = op - 9; sp += 2; break;
            case 0x10: (sp++)->i = (int8_t)code[pc++]; break;
            case 0x11: (sp++)->i = (int16_t)((code[pc] << 8) | code[pc + 1]); pc += 2; break;
            case 0x12: case 0x13: {
                int idx = op == 0x12 ? code[pc++] : ((code[pc] << 8) | code[pc + 1]); if (op == 0x13) pc += 2;
                CPEntry *e = &C->cp[idx];
                if (e->tag == 3) (sp++)->i = e->i;
                else if (e->tag == 8) (sp++)->a = ldc_string(C, idx);
                else if (e->tag == 7) (sp++)->a = vm_class_obj(vm_class(C->cp[e->r.a].utf));
                else (sp++)->i = 0;
                break;
            }
            case 0x14: { int idx = (code[pc] << 8) | code[pc + 1]; pc += 2; sp->l = C->cp[idx].l; sp += 2; break; }
            case 0x15: case 0x19: (sp++)->l = lv[code[pc++]].l; break;
            case 0x16: sp->l = lv[code[pc++]].l; sp += 2; break;
            case 0x1a: case 0x1b: case 0x1c: case 0x1d: (sp++)->l = lv[op - 0x1a].l; break;
            case 0x1e: case 0x1f: case 0x20: case 0x21: sp->l = lv[op - 0x1e].l; sp += 2; break;
            case 0x2a: case 0x2b: case 0x2c: case 0x2d: (sp++)->l = lv[op - 0x2a].l; break;
            case 0x2e: { int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); (sp++)->i = ARR_I(a)[i]; break; }
            case 0x2f: { int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); sp->l = ARR_J(a)[i]; sp += 2; break; }
            case 0x32: { int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); (sp++)->a = ARR_A(a)[i]; break; }
            case 0x33: { int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); (sp++)->i = ARR_B(a)[i]; break; }
            case 0x34: { int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); (sp++)->i = ARR_C(a)[i]; break; }
            case 0x35: { int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); (sp++)->i = ARR_S(a)[i]; break; }
            case 0x36: case 0x3a: lv[code[pc++]] = *--sp; break;
            case 0x37: sp -= 2; lv[code[pc++]] = *sp; break;
            case 0x3b: case 0x3c: case 0x3d: case 0x3e: lv[op - 0x3b] = *--sp; break;
            case 0x3f: case 0x40: case 0x41: case 0x42: sp -= 2; lv[op - 0x3f] = *sp; break;
            case 0x4b: case 0x4c: case 0x4d: case 0x4e: lv[op - 0x4b] = *--sp; break;
            case 0x4f: { int v = (--sp)->i, i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); ARR_I(a)[i] = v; break; }
            case 0x50: { sp -= 2; int64_t v = sp->l; int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); ARR_J(a)[i] = v; break; }
            case 0x53: { Obj *v = (--sp)->a; int i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); ARR_A(a)[i] = v; break; }
            case 0x54: { int v = (--sp)->i, i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); ARR_B(a)[i] = (int8_t)v; break; }
            case 0x55: { int v = (--sp)->i, i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); ARR_C(a)[i] = (uint16_t)v; break; }
            case 0x56: { int v = (--sp)->i, i = (--sp)->i; Obj *a = (--sp)->a; NULLCHK(a); BOUNDS(a, i); ARR_S(a)[i] = (int16_t)v; break; }
            case 0x57: sp--; break;
            case 0x58: sp -= 2; break;
            case 0x59: *sp = sp[-1]; sp++; break;
            case 0x5a: { Val a = sp[-1], b = sp[-2]; sp[-2] = a; sp[-1] = b; *sp++ = a; break; }
            case 0x5b: { Val a = sp[-1], b = sp[-2], c = sp[-3]; sp[-3] = a; sp[-2] = c; sp[-1] = b; *sp++ = a; break; }
            case 0x5c: sp[0] = sp[-2]; sp[1] = sp[-1]; sp += 2; break;
            case 0x5d: { Val a = sp[-1], b = sp[-2], c = sp[-3]; sp[-3] = b; sp[-2] = a; sp[-1] = c; sp[0] = b; sp[1] = a; sp += 2; break; }
            case 0x5f: { Val a = sp[-1]; sp[-1] = sp[-2]; sp[-2] = a; break; }
            case 0x60: sp--; sp[-1].i = (int32_t)((uint32_t)sp[-1].i + (uint32_t)sp->i); break;
            case 0x61: sp -= 2; sp[-2].l = (int64_t)((uint64_t)sp[-2].l + (uint64_t)sp->l); break;
            case 0x64: sp--; sp[-1].i = (int32_t)((uint32_t)sp[-1].i - (uint32_t)sp->i); break;
            case 0x65: sp -= 2; sp[-2].l = (int64_t)((uint64_t)sp[-2].l - (uint64_t)sp->l); break;
            case 0x68: sp--; sp[-1].i = (int32_t)((uint32_t)sp[-1].i * (uint32_t)sp->i); break;
            case 0x69: sp -= 2; sp[-2].l = (int64_t)((uint64_t)sp[-2].l * (uint64_t)sp->l); break;
            case 0x6c: sp--; if (!sp->i) { sp++; THROW("java/lang/ArithmeticException"); }
                       sp[-1].i = (sp[-1].i == INT32_MIN && sp->i == -1) ? INT32_MIN : sp[-1].i / sp->i; break;
            case 0x6d: sp -= 2; if (!sp->l) { sp += 2; THROW("java/lang/ArithmeticException"); }
                       sp[-2].l = (sp[-2].l == INT64_MIN && sp->l == -1) ? INT64_MIN : sp[-2].l / sp->l; break;
            case 0x70: sp--; if (!sp->i) { sp++; THROW("java/lang/ArithmeticException"); }
                       sp[-1].i = (sp->i == -1) ? 0 : sp[-1].i % sp->i; break;
            case 0x71: sp -= 2; if (!sp->l) { sp += 2; THROW("java/lang/ArithmeticException"); }
                       sp[-2].l = (sp->l == -1) ? 0 : sp[-2].l % sp->l; break;
            case 0x74: sp[-1].i = (int32_t)(0u - (uint32_t)sp[-1].i); break;
            case 0x75: sp[-2].l = (int64_t)(0ull - (uint64_t)sp[-2].l); break;
            case 0x78: sp--; sp[-1].i = (int32_t)((uint32_t)sp[-1].i << (sp->i & 31)); break;
            case 0x79: sp--; sp[-2].l = (int64_t)((uint64_t)sp[-2].l << (sp->i & 63)); break;
            case 0x7a: sp--; sp[-1].i = sp[-1].i >> (sp->i & 31); break;
            case 0x7b: sp--; sp[-2].l = sp[-2].l >> (sp->i & 63); break;
            case 0x7c: sp--; sp[-1].i = (int32_t)((uint32_t)sp[-1].i >> (sp->i & 31)); break;
            case 0x7d: sp--; sp[-2].l = (int64_t)((uint64_t)sp[-2].l >> (sp->i & 63)); break;
            case 0x7e: sp--; sp[-1].i &= sp->i; break;
            case 0x7f: sp -= 2; sp[-2].l &= sp->l; break;
            case 0x80: sp--; sp[-1].i |= sp->i; break;
            case 0x81: sp -= 2; sp[-2].l |= sp->l; break;
            case 0x82: sp--; sp[-1].i ^= sp->i; break;
            case 0x83: sp -= 2; sp[-2].l ^= sp->l; break;
            case 0x84: lv[code[pc]].i += (int8_t)code[pc + 1]; pc += 2; break;
            case 0x85: { int32_t v = sp[-1].i; sp[-1].l = v; sp->l = 0; sp++; break; }
            case 0x88: { sp--; sp[-1].i = (int32_t)sp[-1].l; break; }
            case 0x91: sp[-1].i = (int8_t)sp[-1].i; break;
            case 0x92: sp[-1].i = (uint16_t)sp[-1].i; break;
            case 0x93: sp[-1].i = (int16_t)sp[-1].i; break;
            case 0x94: { sp -= 4; int64_t a = sp[0].l, b = sp[2].l; (sp++)->i = a > b ? 1 : a < b ? -1 : 0; break; }
            case 0x99: case 0x9a: case 0x9b: case 0x9c: case 0x9d: case 0x9e: {
                int v = (--sp)->i; int off = (int16_t)((code[pc] << 8) | code[pc + 1]);
                int jmp = op == 0x99 ? v == 0 : op == 0x9a ? v != 0 : op == 0x9b ? v < 0 : op == 0x9c ? v >= 0 : op == 0x9d ? v > 0 : v <= 0;
                pc = jmp ? f->ipc + off : pc + 2; break;
            }
            case 0x9f: case 0xa0: case 0xa1: case 0xa2: case 0xa3: case 0xa4: {
                int b = (--sp)->i, a = (--sp)->i; int off = (int16_t)((code[pc] << 8) | code[pc + 1]);
                int jmp = op == 0x9f ? a == b : op == 0xa0 ? a != b : op == 0xa1 ? a < b : op == 0xa2 ? a >= b : op == 0xa3 ? a > b : a <= b;
                pc = jmp ? f->ipc + off : pc + 2; break;
            }
            case 0xa5: case 0xa6: {
                Obj *b = (--sp)->a, *a = (--sp)->a; int off = (int16_t)((code[pc] << 8) | code[pc + 1]);
                pc = ((op == 0xa5) == (a == b)) ? f->ipc + off : pc + 2; break;
            }
            case 0xa7: pc = f->ipc + (int16_t)((code[pc] << 8) | code[pc + 1]); break;
            case 0xc8: pc = f->ipc + (int32_t)be32(code + pc); break;
            case 0xaa: {
                int p = (f->ipc + 4) & ~3; int32_t def = (int32_t)be32(code + p), lo = (int32_t)be32(code + p + 4), hi = (int32_t)be32(code + p + 8);
                int v = (--sp)->i;
                pc = f->ipc + ((v < lo || v > hi) ? def : (int32_t)be32(code + p + 12 + 4 * (v - lo)));
                break;
            }
            case 0xab: {
                int p = (f->ipc + 4) & ~3; int32_t def = (int32_t)be32(code + p), n = (int32_t)be32(code + p + 4);
                int v = (--sp)->i, target = def;
                for (int i = 0; i < n; i++) if ((int32_t)be32(code + p + 8 + 8 * i) == v) { target = (int32_t)be32(code + p + 12 + 8 * i); break; }
                pc = f->ipc + target; break;
            }
            case 0xac: case 0xb0: case 0xad: case 0xb1: {
                Val r = { 0 }; int two = op == 0xad;
                if (op != 0xb1) { if (two) { sp -= 2; r = *sp; } else r = *--sp; }
                Val *dst = f->locals;
                t->depth--;
                if (t->depth <= base) { if (retval) *retval = r; return N_OK; }
                Frame *cf = &t->frames[t->depth - 1];
                cf->sp = dst;
                if (op != 0xb1) { *cf->sp++ = r; if (two) { cf->sp->l = 0; cf->sp++; } }
                goto next_frame;
            }
            case 0xb2: case 0xb3: {
                int idx = (code[pc] << 8) | code[pc + 1]; pc += 2;
                FieldRef *r = resolve_field(C, idx); if (!r) THROW("java/lang/NoSuchFieldError");
                if (r->cls->init_state == 0) { f->sp = sp; f->pc = f->ipc; if (class_init(t, r->cls) == N_THROW) goto handle_exc; goto next_frame; }
                Val *slot = &r->cls->statics[r->f->slot]; int two = r->f->desc[0] == 'J' || r->f->desc[0] == 'D';
                if (op == 0xb2) { *sp++ = *slot; if (two) { sp->l = 0; sp++; } }
                else { if (two) sp--; *slot = *--sp; }
                break;
            }
            case 0xb4: case 0xb5: {
                int idx = (code[pc] << 8) | code[pc + 1]; pc += 2;
                FieldRef *r = resolve_field(C, idx); if (!r) THROW("java/lang/NoSuchFieldError");
                int two = r->f->desc[0] == 'J' || r->f->desc[0] == 'D';
                if (op == 0xb4) { Obj *o = (--sp)->a; NULLCHK(o); *sp++ = o->f[r->f->slot]; if (two) { sp->l = 0; sp++; } }
                else { if (two) sp--; Val v = *--sp; Obj *o = (--sp)->a; NULLCHK(o); o->f[r->f->slot] = v; }
                break;
            }
            case 0xb6: case 0xb7: case 0xb8: case 0xb9: {
                int idx = (code[pc] << 8) | code[pc + 1]; pc += 2; if (op == 0xb9) pc += 2;
                MethodRef *r = resolve_mref(C, idx, op == 0xb8);
                Val *args = sp - r->nargs;
                Method *target;
                if (op == 0xb8) {
                    if (r->cls->init_state == 0) { f->sp = sp; f->pc = f->ipc; if (class_init(t, r->cls) == N_THROW) goto handle_exc; goto next_frame; }
                    if (!r->m) r->m = vm_find_method(r->cls, r->name, r->desc);
                    target = r->m;
                    if (target && target->fn) target->nargs = r->nargs;
                } else {
                    Obj *self = args[0].a; NULLCHK(self);
                    if (op == 0xb7) { if (!r->m) r->m = vm_find_method(r->cls, r->name, r->desc); target = r->m; }
                    else target = vm_find_method(self->cls, r->name, r->desc);
                }
                if (!target) { vm_log("missing method %s.%s%s", r->cls->name, r->name, r->desc); THROW("java/lang/NoSuchMethodError"); }
                f->sp = args + r->nargs; f->pc = pc;
                int res = vm_invoke(t, target, args);
                if (res == N_THROW) goto handle_exc;
                if (res == N_EXIT) return N_EXIT;
                if (res == N_YIELD) { return N_YIELD; }
                if (res == N_INVOKED) goto next_frame;
                sp = f->sp;
                break;
            }
            case 0xbb: {
                int idx = (code[pc] << 8) | code[pc + 1]; pc += 2;
                Class *k = vm_class(C->cp[C->cp[idx].r.a].utf);
                if (k->init_state == 0) { f->sp = sp; f->pc = f->ipc; if (class_init(t, k) == N_THROW) goto handle_exc; goto next_frame; }
                (sp++)->a = vm_new(k);
                break;
            }
            case 0xbc: {
                int n = (--sp)->i; int ty = code[pc++];
                if (n < 0) THROW("java/lang/NegativeArraySizeException");
                int kind = ty == 4 ? K_ARR_Z : ty == 5 ? K_ARR_C : ty == 8 ? K_ARR_B : ty == 9 ? K_ARR_S : ty == 10 ? K_ARR_I : ty == 11 ? K_ARR_J : K_ARR_I;
                (sp++)->a = vm_new_array(kind, n, NULL);
                break;
            }
            case 0xbd: { pc += 2; int n = (--sp)->i; if (n < 0) THROW("java/lang/NegativeArraySizeException"); (sp++)->a = vm_new_array(K_ARR_A, n, NULL); break; }
            case 0xbe: { Obj *a = (--sp)->a; NULLCHK(a); (sp++)->i = a->len; break; }
            case 0xbf: { Obj *e = (--sp)->a; if (!e) THROW("java/lang/NullPointerException"); t->exc = e; goto handle_exc; }
            case 0xc0: pc += 2; break;      /* checkcast: trusted */
            case 0xc1: {
                int idx = (code[pc] << 8) | code[pc + 1]; pc += 2;
                Obj *o = (--sp)->a; (sp++)->i = o && vm_instanceof(o->cls, C->cp[C->cp[idx].r.a].utf);
                break;
            }
            case 0xc2: case 0xc3: sp--; break;   /* monitors: single threaded */
            case 0xc4: {
                uint8_t op2 = code[pc++]; int idx = (code[pc] << 8) | code[pc + 1]; pc += 2;
                if (op2 == 0x84) { lv[idx].i += (int16_t)((code[pc] << 8) | code[pc + 1]); pc += 2; }
                else if (op2 >= 0x15 && op2 <= 0x19) { if (op2 == 0x16 || op2 == 0x18) { sp->l = lv[idx].l; sp += 2; } else (sp++)->l = lv[idx].l; }
                else if (op2 >= 0x36 && op2 <= 0x3a) { if (op2 == 0x37 || op2 == 0x39) { sp -= 2; lv[idx] = *sp; } else lv[idx] = *--sp; }
                break;
            }
            case 0xc5: {
                int idx = (code[pc] << 8) | code[pc + 1]; int dims = code[pc + 2]; pc += 3;
                const char *desc = C->cp[C->cp[idx].r.a].utf;
                sp -= dims;
                int n0 = sp[0].i, n1 = dims > 1 ? sp[1].i : 0;
                if (n0 < 0 || n1 < 0) THROW("java/lang/NegativeArraySizeException");
                char et = desc[2];
                Obj *outer = vm_new_array(K_ARR_A, n0, NULL);
                (sp++)->a = outer;                 /* keep reachable while filling */
                if (dims >= 2) for (int i = 0; i < n0; i++) {
                    int kind = et == 'I' ? K_ARR_I : et == 'B' ? K_ARR_B : et == 'Z' ? K_ARR_Z : et == 'C' ? K_ARR_C : et == 'S' ? K_ARR_S : et == 'J' ? K_ARR_J : K_ARR_A;
                    ARR_A(outer)[i] = vm_new_array(kind, n1, NULL);
                }
                break;
            }
            case 0xc6: case 0xc7: {
                Obj *a = (--sp)->a; int off = (int16_t)((code[pc] << 8) | code[pc + 1]);
                pc = ((op == 0xc6) == (a == NULL)) ? f->ipc + off : pc + 2; break;
            }
            default:
                vm_log("unsupported opcode 0x%02x in %s.%s", op, C->name, m->name);
                THROW("java/lang/InternalError");
            }
            continue;
        handle_exc:
            f->sp = sp; f->pc = pc;
            if (!find_handler(t, base)) {
                if (t->exc) vm_log("uncaught %s in %s.%s (pc %d)", t->exc->cls->name, C->name, m->name, f->ipc);
                return N_THROW;
            }
            goto next_frame;
        }
    next_frame:;
        if (t->depth > base) { Frame *nf = &t->frames[t->depth - 1]; (void)nf; }
    }
    return N_OK;
}

/* the inner loop keeps sp/pc in locals: save them back on frame switches */
int vm_call_sync(Thread *t, Method *m, Val *args, Val *ret) {
    Val *at = t->depth ? t->frames[t->depth - 1].sp : t->stack;
    for (int i = 0; i < m->nargs && args; i++) at[i] = args[i];
    int base = t->depth;
    if (m->fn) {
        Val r; r.l = 0; int res = m->fn(t, at, &r);
        if (ret) *ret = r;
        if (res != N_INVOKED) return res == N_YIELD ? N_OK : res;
    } else {
        int res = vm_push_frame(t, m, at);
        if (res == N_THROW) return N_THROW;
    }
    int r;
    do { r = exec(t, base, ret); } while (r == N_YIELD && t->depth > base);   /* sleeps inside sync calls don't yield */
    if (t->depth > base) t->depth = base;
    return r;
}

int vm_run(Thread *t, uint32_t now_ms) {
    vm_now = now_ms;
    if (t->done) return N_EXIT;
    if (t->wake_ms && now_ms < t->wake_ms) return N_YIELD;
    t->wake_ms = 0;
    int r = exec(t, 0, NULL);
    if (r == N_OK || r == N_THROW || r == N_EXIT) t->done = 1;
    if (heap_since_gc > (size_t)3 << 20) {
        extern uint32_t (*midp_clock)(void); extern uint32_t midp_t_gc;
        uint32_t t0 = midp_clock ? midp_clock() : 0; vm_gc(); if (midp_clock) midp_t_gc += midp_clock() - t0;
    }
    return r;
}
