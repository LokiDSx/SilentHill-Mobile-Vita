/* A small Java virtual machine for old phone games (CLDC 1.0 / MIDP 1.0-2.0 subset).
 * It loads the classes straight from the game's own .jar and runs the original bytecode.
 * Only the library calls the game actually uses are provided (see midp.c). */
#ifndef JVM_H
#define JVM_H
#include <stdint.h>
#include <stddef.h>

typedef struct Obj Obj;
typedef struct Class Class;
typedef struct Method Method;
typedef struct Thread Thread;

typedef union { int32_t i; int64_t l; Obj *a; } Val;

enum { K_INST, K_ARR_Z, K_ARR_B, K_ARR_C, K_ARR_S, K_ARR_I, K_ARR_J, K_ARR_A, K_STR };

struct Obj {
    Class *cls;
    Obj *gc_next;
    uint8_t kind, mark;
    int32_t len;                      /* arrays / strings: element count */
    void *nat;                        /* native payload (library objects) */
    Val f[];                          /* instance fields, or array / string data */
};
#define ARR_B(o) ((int8_t *)(o)->f)
#define ARR_C(o) ((uint16_t *)(o)->f)
#define ARR_S(o) ((int16_t *)(o)->f)
#define ARR_I(o) ((int32_t *)(o)->f)
#define ARR_J(o) ((int64_t *)(o)->f)
#define ARR_A(o) ((Obj **)(o)->f)
#define STR_C(o) ((uint16_t *)(o)->nat)     /* strings keep their characters in a separate buffer */

typedef struct { uint8_t tag; union { int32_t i; int64_t l; char *utf; struct { uint16_t a, b; } r; }; void *res; } CPEntry;
typedef struct { uint16_t start, end, handler, type; } ExcEntry;
typedef struct { char *name, *desc; int is_static, slot, is_ref; } Field;

typedef int (*NativeFn)(Thread *t, Val *args, Val *ret);
enum { N_OK = 0, N_THROW, N_YIELD, N_INVOKED, N_EXIT };

struct Method {
    char *name, *desc; uint16_t flags; Class *cls;
    uint8_t *code; int code_len, max_locals, max_stack;
    ExcEntry *exc; int nexc;
    int nargs, ret;                   /* arg slots incl. this; ret: 0 void, 1 one slot, 2 long */
    NativeFn fn;
};

struct Class {
    char *name, *super_name;
    Class *super;
    char **ifaces; int nifaces;
    Field *fields; int nfields;
    Method *methods; int nmethods;
    CPEntry *cp; int cpn;
    int ninst;                        /* instance slots including superclasses */
    Val *statics;
    int init_state;                   /* 0 not, 1 running, 2 done */
    int is_lib;
    Obj *class_obj;
    Class *next;
};

#define MAXFRAMES 256
#define STACKVALS 16384
typedef struct { Method *m; int pc, ipc; Val *locals, *sp; } Frame;

struct Thread {
    Val stack[STACKVALS];
    Frame frames[MAXFRAMES];
    int depth;
    Obj *exc;                         /* pending exception */
    uint32_t wake_ms;                 /* sleeping until */
    int done;
    Obj *thread_obj;
};

/* vm core (jvm.c) */
int     vm_open_jar(const char *path);
const uint8_t *vm_resource(const char *name, int *len);   /* file from the jar (decompressed, cached) */
Class  *vm_class(const char *name);                       /* load / find a class (library classes are synthesized) */
int     vm_instanceof(Class *c, const char *name);
Obj    *vm_new(Class *c);
Obj    *vm_new_array(int kind, int n, Class *elem);
Obj    *vm_str(const uint16_t *s, int n);
Obj    *vm_str_utf8(const char *s);
char   *vm_str_to_utf8(Obj *s);                           /* caller frees */
void    vm_throw(Thread *t, const char *cls, const char *msg);
Method *vm_find_method(Class *c, const char *name, const char *desc);
int     vm_invoke(Thread *t, Method *m, Val *args);       /* push a frame (N_INVOKED) or run a native */
int     vm_push_frame(Thread *t, Method *m, Val *args_at);
Obj    *vm_class_obj(Class *c);
int     vm_call_sync(Thread *t, Method *m, Val *args, Val *ret);   /* run to completion */
int     vm_run(Thread *t, uint32_t now_ms);               /* run until the thread sleeps / ends */
Thread *vm_thread_new(void);
void    vm_gc(void);
void    vm_reset(void);
extern Thread *vm_threads[8]; extern int vm_nthreads;
extern uint32_t vm_now;
extern void (*vm_log)(const char *fmt, ...);
extern void (*vm_patch)(Class *c);                     /* called once per game class after loading */
extern const char *(*vm_translate)(const uint16_t *s, int n, int *outlen);   /* string constant hook */

/* native registry (midp.c) */
NativeFn midp_native(const char *cls, const char *name, const char *desc);
void     midp_mark(Obj *o);                               /* mark refs held by native payloads */
void     midp_free(Obj *o);
void     midp_roots(void);
int      midp_static(const char *cls, const char *field, Val *out);   /* library static fields (System.out) */
#endif
