/* libc, libm, C++ runtime and Android log functions the library imports. */
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---------------------------------------------------------------- guest printf */
static int fmt_core(char *out, int cap, const char *fmt, uint32_t (*next)(void *), void *ctx, int (*align8)(void *)) {
    int o = 0;
    #define PUT(c) do { if (o < cap - 1) out[o] = (c); o++; } while (0)
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { PUT(*p); continue; }
        char spec[32]; int k = 0; spec[k++] = '%'; p++;
        while (*p && strchr("-+ #0", *p) && k < 20) spec[k++] = *p++;
        while (*p && ((*p >= '0' && *p <= '9') || *p == '.' || *p == '*') && k < 28) {
            if (*p == '*') { int w = (int)next(ctx); k += snprintf(spec + k, 32 - k, "%d", w); p++; } else spec[k++] = *p++;
        }
        int lng = 0;
        while (*p == 'l' || *p == 'h' || *p == 'z') { if (*p == 'l') lng++; p++; }
        char c = *p; if (!c) break;
        char buf[512]; buf[0] = 0;
        spec[k++] = c; spec[k] = 0;
        switch (c) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'c':
            if (lng >= 2) {
                align8(ctx); uint32_t lo = next(ctx), hi = next(ctx);
                char s2[40]; memcpy(s2, spec, k - 1); strcpy(s2 + k - 1, c == 'd' || c == 'i' ? "lld" : c == 'u' ? "llu" : c == 'x' ? "llx" : "llX");
                snprintf(buf, sizeof buf, s2, (unsigned long long)r64(lo, hi));
            } else snprintf(buf, sizeof buf, spec, next(ctx));
            break;
        case 'p': snprintf(buf, sizeof buf, "0x%08x", next(ctx)); break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
            align8(ctx); uint32_t lo = next(ctx), hi = next(ctx);
            snprintf(buf, sizeof buf, spec, r2d(lo, hi)); break;
        }
        case 's': { uint32_t a = next(ctx); snprintf(buf, sizeof buf, spec, a ? (const char *)PTR(a) : "(null)"); break; }
        case '%': buf[0] = '%'; buf[1] = 0; break;
        default: snprintf(buf, sizeof buf, "%%%c", c); break;
        }
        for (char *q = buf; *q; q++) PUT(*q);
    }
    if (cap > 0) out[o < cap ? o : cap - 1] = 0;
    return o;
    #undef PUT
}
typedef struct { int i; } RegArgs;
static uint32_t reg_next(void *c) { return ARG(((RegArgs *)c)->i++); }
static int reg_align(void *c) { RegArgs *a = (RegArgs *)c; if (a->i & 1) a->i++; return 0; }
typedef struct { uint32_t p; } VaArgs;
static uint32_t va_next(void *c) { VaArgs *v = (VaArgs *)c; uint32_t x = LD32(v->p); v->p += 4; return x; }
static int va_align(void *c) { VaArgs *v = (VaArgs *)c; v->p = (v->p + 7) & ~7u; return 0; }
int guest_format(char *out, int cap, const char *fmt, int first) { RegArgs a = { first }; return fmt_core(out, cap, fmt, reg_next, &a, reg_align); }
int guest_vformat(char *out, int cap, const char *fmt, uint32_t va) { VaArgs v = { va }; return fmt_core(out, cap, fmt, va_next, &v, va_align); }

/* ---------------------------------------------------------------- imports */
#define H(name) void H_##name(void)
H(_Znwj) { void *p = calloc(1, ARG(0) ? ARG(0) : 1); RET(GADDR(p)); }
H(_Znaj) { void *p = calloc(1, ARG(0) ? ARG(0) : 1); RET(GADDR(p)); }
H(_ZdlPv) { free(PTR(ARG(0))); }
H(malloc) { RET(GADDR(malloc(ARG(0)))); }
H(calloc) { RET(GADDR(calloc(ARG(0), ARG(1)))); }
H(free) { free(PTR(ARG(0))); }
H(realloc) { RET(GADDR(realloc(PTR(ARG(0)), ARG(1)))); }
H(memcpy) { memmove(PTR(ARG(0)), PTR(ARG(1)), ARG(2)); }   /* r0 is returned unchanged */
H(memset) { memset(PTR(ARG(0)), (int)ARG(1), ARG(2)); }
H(strcmp) { RET(strcmp((const char *)PTR(ARG(0)), (const char *)PTR(ARG(1)))); }
H(strncmp) { RET(strncmp((const char *)PTR(ARG(0)), (const char *)PTR(ARG(1)), ARG(2))); }
H(sprintf) { char buf[4096]; int n = guest_format(buf, sizeof buf, (const char *)PTR(ARG(1)), 2); memcpy(PTR(ARG(0)), buf, strlen(buf) + 1); RET(n); }
H(printf) { char buf[2048]; int n = guest_format(buf, sizeof buf, (const char *)PTR(ARG(0)), 1); host_log("printf: %s", buf); RET(n); }
H(__android_log_print) { char buf[2048]; guest_format(buf, sizeof buf, (const char *)PTR(ARG(2)), 3); host_log("[%s] %s", (const char *)PTR(ARG(1)), buf); RET(0); }
static uint64_t rnd48 = 0x1234ABCD330EULL;
H(lrand48) { rnd48 = (rnd48 * 0x5DEECE66DULL + 0xB) & ((1ULL << 48) - 1); RET((uint32_t)(rnd48 >> 17)); }
H(sinf) { RETF(sinf(ARGF(0))); }
H(cosf) { RETF(cosf(ARGF(0))); }
H(acosf) { float x = ARGF(0); if (x > 1) x = 1; if (x < -1) x = -1; RETF(acosf(x)); }
H(fmodf) { RETF(fmodf(ARGF(0), ARGF(1))); }
H(floor) { double d = floor(r2d(ARG(0), ARG(1))); cpu.r[0] = d2lo(d); cpu.r[1] = d2hi(d); }
H(sqrt) { double d = sqrt(r2d(ARG(0), ARG(1))); cpu.r[0] = d2lo(d); cpu.r[1] = d2hi(d); }
H(abort) { host_fatal("The game stopped (abort)."); }
H(__stack_chk_fail) { host_fatal("The game stopped (stack check)."); }
H(__cxa_pure_virtual) { host_fatal("The game stopped (pure virtual call)."); }
H(__cxa_begin_cleanup) { host_fatal("The game stopped (exception)."); }
H(__cxa_call_unexpected) { host_fatal("The game stopped (exception)."); }
H(__cxa_type_match) { RET(0); }
H(__gnu_Unwind_Find_exidx) { RET(0); }

static uint32_t stack_guard = 0x2A4F17C3;

typedef struct { const char *name; HostFn fn; } Imp;
#define I(n) { #n, H_##n }
extern void gles_imports(const char *name, HostFn *out);
static const Imp imps[] = {
    I(_Znwj), I(_Znaj), I(_ZdlPv), I(malloc), I(calloc), I(free), I(realloc), I(memcpy), I(memset), I(strcmp), I(strncmp),
    I(sprintf), I(printf), I(__android_log_print), I(lrand48), I(sinf), I(cosf), I(acosf), I(fmodf), I(floor), I(sqrt),
    I(abort), I(__stack_chk_fail), I(__cxa_pure_virtual), I(__cxa_begin_cleanup), I(__cxa_call_unexpected),
    I(__cxa_type_match), I(__gnu_Unwind_Find_exidx),
};

uint32_t host_import(const char *name) {
    if (!strcmp(name, "__stack_chk_guard")) return GADDR(&stack_guard);
    for (size_t i = 0; i < sizeof imps / sizeof imps[0]; i++) if (!strcmp(imps[i].name, name)) return host_addr(imps[i].fn, name);
    HostFn f = 0; gles_imports(name, &f);
    if (f) return host_addr(f, name);
    return 0;
}
