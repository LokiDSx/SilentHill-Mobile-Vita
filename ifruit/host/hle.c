/* The C library, maths, stdio, pthread, zlib and Android log functions libifruit.so imports.
 * The app runs its own work on one thread (Java's andThread posts "background" jobs back to us),
 * so the pthread functions only need to keep simple bookkeeping. */
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <ctype.h>
#include <time.h>
#include <zlib.h>
#ifndef PSP
#include <sys/time.h>
#endif

/* ---------------------------------------------------------------- guest printf */
static int fmt_core(char *out, int cap, const char *fmt, uint32_t (*next)(void *), void *ctx, int (*align8)(void *)) {
    int o = 0;
    #define PUT(c) do { if (o < cap - 1) out[o] = (c); o++; } while (0)
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { PUT(*p); continue; }
        char spec[32]; int k = 0; spec[k++] = '%'; p++;
        while (*p && strchr("-+ #0'", *p) && k < 20) spec[k++] = *p++;
        while (*p && ((*p >= '0' && *p <= '9') || *p == '.' || *p == '*') && k < 28) {
            if (*p == '*') { int w = (int)next(ctx); k += snprintf(spec + k, 32 - k, "%d", w); p++; } else spec[k++] = *p++;
        }
        int lng = 0;
        while (*p == 'l' || *p == 'h' || *p == 'z' || *p == 'j' || *p == 't' || *p == 'L' || *p == 'q') { if (*p == 'l' || *p == 'q' || *p == 'j') lng++; p++; }
        char c = *p; if (!c) break;
        char buf[1024]; buf[0] = 0;
        spec[k++] = c; spec[k] = 0;
        switch (c) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'c':
            if (lng >= 2) {
                align8(ctx); uint32_t lo = next(ctx), hi = next(ctx);
                char s2[40]; memcpy(s2, spec, k - 1); strcpy(s2 + k - 1, c == 'd' || c == 'i' ? "lld" : c == 'u' ? "llu" : c == 'x' ? "llx" : c == 'o' ? "llo" : "llX");
                snprintf(buf, sizeof buf, s2, (unsigned long long)r64(lo, hi));
            } else snprintf(buf, sizeof buf, spec, next(ctx));
            break;
        case 'p': snprintf(buf, sizeof buf, "0x%08x", next(ctx)); break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
            align8(ctx); uint32_t lo = next(ctx), hi = next(ctx);
            snprintf(buf, sizeof buf, spec, r2d(lo, hi)); break;
        }
        case 's': { uint32_t a = next(ctx); snprintf(buf, sizeof buf, spec, a ? (const char *)PTR(a) : "(null)"); break; }
        case 'n': next(ctx); break;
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

#define H(name) void H_##name(void)
#define S(i) ((const char *)PTR(ARG(i)))
#define D(i) r2d(ARG(i), ARG((i) + 1))
#define RETD(x) do { double d_ = (x); cpu.r[0] = d2lo(d_); cpu.r[1] = d2hi(d_); } while (0)

/* ---------------------------------------------------------------- memory and strings */
H(malloc) { RET(GADDR(malloc(ARG(0) ? ARG(0) : 1))); }
H(calloc) { RET(GADDR(calloc(ARG(0) ? ARG(0) : 1, ARG(1) ? ARG(1) : 1))); }
H(free) { free(PTR(ARG(0))); }
H(realloc) { RET(GADDR(realloc(PTR(ARG(0)), ARG(1) ? ARG(1) : 1))); }
H(__aeabi_memcpy) { memcpy(PTR(ARG(0)), PTR(ARG(1)), ARG(2)); }
H(__aeabi_memmove) { memmove(PTR(ARG(0)), PTR(ARG(1)), ARG(2)); }
H(__aeabi_memset) { memset(PTR(ARG(0)), (int)ARG(2), ARG(1)); }      /* (dest, n, c) */
H(memchr) { RET(GADDR(memchr(PTR(ARG(0)), (int)ARG(1), ARG(2)))); }
H(memcmp) { RET(memcmp(PTR(ARG(0)), PTR(ARG(1)), ARG(2))); }
H(strlen) { RET(strlen(S(0))); }
H(strcmp) { RET(strcmp(S(0), S(1))); }
H(strncmp) { RET(strncmp(S(0), S(1), ARG(2))); }
H(strncasecmp) { RET(strncasecmp(S(0), S(1), ARG(2))); }
H(strcpy) { strcpy((char *)PTR(ARG(0)), S(1)); }
H(strncpy) { strncpy((char *)PTR(ARG(0)), S(1), ARG(2)); }
H(strcat) { strcat((char *)PTR(ARG(0)), S(1)); }
H(strchr) { RET(GADDR(strchr(S(0), (int)ARG(1)))); }
H(strstr) { RET(GADDR(strstr(S(0), S(1)))); }
H(strlcpy) { size_t n = ARG(2), l = strlen(S(1)); char *d = (char *)PTR(ARG(0)); if (n) { size_t c = l < n - 1 ? l : n - 1; memcpy(d, S(1), c); d[c] = 0; } RET(l); }
H(strtol) { char *e; long v = strtol(S(0), &e, (int)ARG(2)); if (ARG(1)) ST32(ARG(1), GADDR(e)); RET(v); }
H(strtoul) { char *e; unsigned long v = strtoul(S(0), &e, (int)ARG(2)); if (ARG(1)) ST32(ARG(1), GADDR(e)); RET(v); }
H(strtoll) { char *e; long long v = strtoll(S(0), &e, (int)ARG(2)); if (ARG(1)) ST32(ARG(1), GADDR(e)); cpu.r[0] = (uint32_t)v; cpu.r[1] = (uint32_t)((unsigned long long)v >> 32); }
H(strtoull) { char *e; unsigned long long v = strtoull(S(0), &e, (int)ARG(2)); if (ARG(1)) ST32(ARG(1), GADDR(e)); cpu.r[0] = (uint32_t)v; cpu.r[1] = (uint32_t)(v >> 32); }
H(atoi) { RET(atoi(S(0))); }
static char errbuf[64];
H(strerror) { snprintf(errbuf, sizeof errbuf, "error %d", (int)ARG(0)); RET(GADDR(errbuf)); }
H(isblank) { int c = (int)ARG(0); RET(c == ' ' || c == '\t'); }
H(isspace) { int c = (int)ARG(0); RET(c >= 0 && c < 256 && isspace(c)); }
H(isupper) { int c = (int)ARG(0); RET(c >= 'A' && c <= 'Z'); }
H(tolower) { int c = (int)ARG(0); RET(c >= 'A' && c <= 'Z' ? c + 32 : c); }
H(toupper) { int c = (int)ARG(0); RET(c >= 'a' && c <= 'z' ? c - 32 : c); }
H(wcscmp) { const int32_t *a = (const int32_t *)PTR(ARG(0)), *b = (const int32_t *)PTR(ARG(1)); while (*a && *a == *b) { a++; b++; } RET(*a < *b ? -1 : *a > *b); }
H(sscanf) { /* guest pointers are host pointers: hand them straight to the host's sscanf */
    RET(sscanf(S(0), S(1), PTR(ARG(2)), PTR(ARG(3)), PTR(ARG(4)), PTR(ARG(5)), PTR(ARG(6)), PTR(ARG(7)), PTR(ARG(8)), PTR(ARG(9)), PTR(ARG(10)), PTR(ARG(11)))); }
H(vsscanf) { uint32_t v = ARG(2); void *p[10]; for (int i = 0; i < 10; i++) p[i] = PTR(LD32(v + 4 * i));
    RET(sscanf(S(0), S(1), p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9])); }
H(vasprintf) { char buf[8192]; guest_vformat(buf, sizeof buf, S(1), ARG(2)); char *m = strdup(buf); ST32(ARG(0), GADDR(m)); RET(strlen(buf)); }
static int qcmp_fn; static uint32_t qcmp_addr;
static void gsort(uint8_t *b, size_t n, size_t sz, uint32_t cmp) {     /* insertion + shell sort calling guest compare */
    uint8_t *t = (uint8_t *)malloc(sz);
    for (size_t gap = n / 2; gap > 0; gap /= 2)
        for (size_t i = gap; i < n; i++) {
            memcpy(t, b + i * sz, sz); size_t j = i;
            while (j >= gap && (int32_t)guest_call(cmp, 2, GADDR(b + (j - gap) * sz), GADDR(t)) > 0) { memcpy(b + j * sz, b + (j - gap) * sz, sz); j -= gap; }
            memcpy(b + j * sz, t, sz);
        }
    free(t);
}
H(qsort) { (void)qcmp_fn; (void)qcmp_addr; gsort((uint8_t *)PTR(ARG(0)), ARG(1), ARG(2), ARG(3)); }

/* ---------------------------------------------------------------- maths (soft-float ABI: doubles in register pairs) */
#define D1(n) H(n) { RETD(n(D(0))); }
#define D2(n) H(n) { RETD(n(D(0), D(2))); }
#define F1(n) H(n) { RETF(n(ARGF(0))); }
D1(acos) D1(acosh) D1(asin) D1(asinh) D1(atan) D1(atanh) D1(cbrt) D1(ceil) D1(cos) D1(cosh) D1(erf) D1(erfc) D1(exp) D1(exp2)
D1(expm1) D1(floor) D1(lgamma) D1(log) D1(log10) D1(log1p) D1(logb) D1(nearbyint) D1(rint) D1(sin) D1(sinh) D1(sqrt) D1(tan)
D1(tanh) D1(tgamma)
D2(atan2) D2(fmod) D2(hypot) D2(nextafter) D2(pow) D2(remainder)
F1(ceilf) F1(cosf) F1(floorf) F1(rintf) F1(sinf) F1(sqrtf)
H(nextafterf) { RETF(nextafterf(ARGF(0), ARGF(1))); }
H(ldexp) { RETD(ldexp(D(0), (int)ARG(2))); }
H(scalbn) { RETD(scalbn(D(0), (int)ARG(2))); }
H(scalbnl) { RETD(scalbn(D(0), (int)ARG(2))); }
H(modf) { double ip; double f = modf(D(0), &ip); uint32_t p = ARG(2); ST32(p, d2lo(ip)); ST32(p + 4, d2hi(ip)); RETD(f); }
H(remquo) { int q; double r = remquo(D(0), D(2), &q); ST32(ARG(4), (uint32_t)q); RETD(r); }
H(lrint) { RET((int32_t)lrint(D(0))); }
H(llrint) { long long v = llrint(D(0)); cpu.r[0] = (uint32_t)v; cpu.r[1] = (uint32_t)((unsigned long long)v >> 32); }
H(__fpclassifyd) { double d = D(0); int c = fpclassify(d); /* bionic: FP_INFINITE 1, NAN 2, NORMAL 4, SUBNORMAL 8, ZERO 16 */
    RET(c == FP_INFINITE ? 1 : c == FP_NAN ? 2 : c == FP_NORMAL ? 4 : c == FP_SUBNORMAL ? 8 : 16); }
H(__isfinite) { RET(isfinite(D(0)) != 0); }
H(__signbit) { RET(signbit(D(0)) != 0); }
static uint64_t rnd48 = 0x1234ABCD330EULL;
H(lrand48) { rnd48 = (rnd48 * 0x5DEECE66DULL + 0xB) & ((1ULL << 48) - 1); RET((uint32_t)(rnd48 >> 17)); }
H(srand48) { rnd48 = ((uint64_t)ARG(0) << 16) | 0x330E; }

/* ---------------------------------------------------------------- time */
H(time) { uint32_t t = (uint32_t)time(NULL); if (ARG(0)) ST32(ARG(0), t); RET(t); }
H(gettimeofday) {
    uint32_t ms = host_time_ms(); static uint32_t base;
    if (!base) base = (uint32_t)time(NULL);
    if (ARG(0)) { ST32(ARG(0), base + ms / 1000); ST32(ARG(0) + 4, (ms % 1000) * 1000); }
    RET(0);
}
static void tm_in(struct tm *t, uint32_t g) { memset(t, 0, sizeof *t); int *p = (int *)PTR(g);
    t->tm_sec = p[0]; t->tm_min = p[1]; t->tm_hour = p[2]; t->tm_mday = p[3]; t->tm_mon = p[4]; t->tm_year = p[5]; t->tm_wday = p[6]; t->tm_yday = p[7]; t->tm_isdst = p[8]; }
static void tm_out(uint32_t g, const struct tm *t) { int *p = (int *)PTR(g);
    p[0] = t->tm_sec; p[1] = t->tm_min; p[2] = t->tm_hour; p[3] = t->tm_mday; p[4] = t->tm_mon; p[5] = t->tm_year; p[6] = t->tm_wday; p[7] = t->tm_yday; p[8] = t->tm_isdst; }
H(mktime) { struct tm t; tm_in(&t, ARG(0)); time_t r = mktime(&t); tm_out(ARG(0), &t); RET((uint32_t)r); }
H(strftime) { struct tm t; tm_in(&t, ARG(3)); RET(strftime((char *)PTR(ARG(0)), ARG(1), S(2), &t)); }
H(nanosleep) { RET(0); }
H(sched_yield) { RET(0); }
H(sysconf) { int n = (int)ARG(0); RET(n == 39 ? 4096 : n == 96 || n == 97 ? 1 : 0); }
H(getpid) { RET(1000); }
H(getenv) { RET(0); }
static char locale_c[] = "C";
H(setlocale) { RET(GADDR(locale_c)); }

/* ---------------------------------------------------------------- files: guest paths are mapped into the data folder */
static const char *map_path(const char *p, char *out, size_t n) {
    const char *base = host_data_dir();
    const char *q = p;
    /* Android locations -> <data>/user/<last parts> */
    static const char *pre[] = { "/data/data/com.rockstargames.ifruit/", "/sdcard/", "/mnt/sdcard/", "/storage/emulated/0/", NULL };
    for (int i = 0; pre[i]; i++) if (!strncmp(p, pre[i], strlen(pre[i]))) { q = p + strlen(pre[i]); break; }
    while (*q == '/') q++;
    snprintf(out, n, "%s/user/%s", base, q);
    return out;
}
static uint8_t fake_sf[3 * 84];   /* bionic's stdin/stdout/stderr FILE structs */
static int is_std(uint32_t f) { return f >= GADDR(fake_sf) && f < GADDR(fake_sf) + sizeof fake_sf; }
H(fopen) {
    char p[700]; map_path(S(0), p, sizeof p);
    const char *mode = S(1);
    if (strchr(mode, 'w') || strchr(mode, 'a')) {           /* make the folders */
        char d[700]; snprintf(d, sizeof d, "%s", p);
        for (char *s = d + strlen(host_data_dir()) + 1; *s; s++) if (*s == '/') { *s = 0; host_mkdir(d); *s = '/'; }
    }
    FILE *f = fopen(p, mode);
    RET(GADDR(f));
}
H(fclose) { if (!is_std(ARG(0)) && ARG(0)) fclose((FILE *)PTR(ARG(0))); RET(0); }
H(fread) { RET(is_std(ARG(3)) ? 0 : fread(PTR(ARG(0)), ARG(1), ARG(2), (FILE *)PTR(ARG(3)))); }
H(fwrite) { if (is_std(ARG(3))) { RET(ARG(2)); return; } RET(fwrite(PTR(ARG(0)), ARG(1), ARG(2), (FILE *)PTR(ARG(3)))); }
H(fseek) { RET(is_std(ARG(0)) ? -1 : fseek((FILE *)PTR(ARG(0)), (long)(int32_t)ARG(1), (int)ARG(2))); }
H(ftell) { RET(is_std(ARG(0)) ? 0 : ftell((FILE *)PTR(ARG(0)))); }
H(fputc) { RET(ARG(0)); }
H(fputwc) { RET(ARG(0)); }
H(fprintf) { char buf[2048]; int n = guest_format(buf, sizeof buf, S(1), 2); if (is_std(ARG(0))) host_log("fprintf: %s", buf); else fputs(buf, (FILE *)PTR(ARG(0))); RET(n); }
H(remove) { char p[700]; RET(remove(map_path(S(0), p, sizeof p))); }
H(rename) { char a[700], b[700]; RET(rename(map_path(S(0), a, sizeof a), map_path(S(1), b, sizeof b))); }
static int32_t err_no;
H(__errno) { RET(GADDR(&err_no)); }

/* ---------------------------------------------------------------- no network on the PSP */
H(socket) { err_no = 97; RET(-1); }
H(bind) { RET(-1); } H(close) { RET(0); } H(fcntl) { RET(0); } H(sendto) { RET(-1); } H(recvfrom) { RET(-1); }
H(recvmsg) { RET(-1); } H(setsockopt) { RET(0); } H(shutdown) { RET(0); } H(inet_pton) { RET(0); } H(inet_ntop) { RET(0); }

/* ---------------------------------------------------------------- pthread (one thread) */
H(pthread_mutex_init) { RET(0); } H(pthread_mutex_destroy) { RET(0); } H(pthread_mutex_lock) { RET(0); }
H(pthread_mutex_trylock) { RET(0); } H(pthread_mutex_unlock) { RET(0); } H(pthread_mutexattr_init) { RET(0); }
H(pthread_mutexattr_settype) { RET(0); } H(pthread_mutexattr_destroy) { RET(0); }
H(pthread_cond_wait) { RET(0); } H(pthread_cond_timedwait) { RET(110); } H(pthread_cond_signal) { RET(0); }
H(pthread_cond_broadcast) { RET(0); } H(pthread_cond_destroy) { RET(0); }
H(pthread_self) { RET(1); } H(pthread_equal) { RET(ARG(0) == ARG(1)); } H(pthread_detach) { RET(0); } H(pthread_join) { RET(0); }
static uint32_t tls[128]; static int ntls;
H(pthread_key_create) { if (ntls >= 128) { RET(11); return; } ST32(ARG(0), (uint32_t)ntls++); RET(0); }
H(pthread_key_delete) { RET(0); }
H(pthread_getspecific) { uint32_t k = ARG(0); RET(k < 128 ? tls[k] : 0); }
H(pthread_setspecific) { uint32_t k = ARG(0); if (k < 128) tls[k] = ARG(1); RET(0); }
H(pthread_once) { uint32_t o = ARG(0); if (!LD32(o)) { ST32(o, 1); guest_call(ARG(1), 0); } RET(0); }

/* ---------------------------------------------------------------- zlib: z_stream has the same layout on 32-bit hosts */
H(deflateInit2_) { RET(deflateInit2_((z_streamp)PTR(ARG(0)), (int)ARG(1), (int)ARG(2), (int)ARG(3), (int)ARG(4), (int)ARG(5), S(6), (int)ARG(7))); }
H(deflateBound) { RET(deflateBound((z_streamp)PTR(ARG(0)), ARG(1))); }
H(deflate) { RET(deflate((z_streamp)PTR(ARG(0)), (int)ARG(1))); }
H(deflateEnd) { RET(deflateEnd((z_streamp)PTR(ARG(0)))); }

/* ---------------------------------------------------------------- process, logging, C++ runtime hooks */
H(abort) { host_fatal("The app stopped (abort)."); }
H(exit) { host_fatal("The app exited (%d).", (int)ARG(0)); }
H(raise) { host_fatal("The app stopped (signal %d).", (int)ARG(0)); }
H(__stack_chk_fail) { host_fatal("The app stopped (stack check)."); }
H(__assert2) { host_log("assert: %s:%d %s: %s", S(0), (int)ARG(1), S(2), S(3)); host_fatal("The app stopped (assert)."); }
H(__cxa_atexit) { RET(0); }
H(__cxa_finalize) { }
H(dl_unwind_find_exidx) { RET(0); }
H(dlopen) { RET(0); }
H(dlsym) { RET(0); }
H(__android_log_write) { host_log("[%s] %s", S(1), S(2)); RET(1); }
H(__android_log_vprint) { char buf[2048]; guest_vformat(buf, sizeof buf, S(2), ARG(3)); host_log("[%s] %s", S(1), buf); RET(1); }
H(__android_log_assert) { char buf[2048]; guest_format(buf, sizeof buf, ARG(2) ? S(2) : "", 3); host_log("assert [%s] %s", ARG(1) ? S(1) : "", buf); host_fatal("The app stopped (log assert)."); }

/* ---------------------------------------------------------------- data imports */
static uint32_t stack_guard = 0x2A4F17C3;
static char ctype_tab[257]; static int16_t lower_tab[257], upper_tab[257];
static uint32_t ctype_ptr, lower_ptr, upper_ptr;
static void make_tables(void) {
    for (int c = 0; c < 256; c++) {
        int f = 0;
        if (c >= 'A' && c <= 'Z') f |= 0x01; if (c >= 'a' && c <= 'z') f |= 0x02; if (c >= '0' && c <= '9') f |= 0x04;
        if (c == ' ' || (c >= 9 && c <= 13)) f |= 0x08; if (c > 32 && c < 127 && !(f & 7)) f |= 0x10;
        if (c < 32 || c == 127) f |= 0x20; if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) f |= 0x40;
        if (c == ' ') f |= 0x80;
        ctype_tab[c + 1] = (char)f;
        lower_tab[c + 1] = (int16_t)(c >= 'A' && c <= 'Z' ? c + 32 : c); upper_tab[c + 1] = (int16_t)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    lower_tab[0] = upper_tab[0] = -1;
    ctype_ptr = GADDR(ctype_tab); lower_ptr = GADDR(lower_tab); upper_ptr = GADDR(upper_tab);
}

typedef struct { const char *name; HostFn fn; } Imp;
#define I(n) { #n, H_##n }
static const Imp imps[] = {
    I(malloc), I(calloc), I(free), I(realloc), I(__aeabi_memcpy), I(__aeabi_memmove), I(__aeabi_memset), I(memchr), I(memcmp),
    I(strlen), I(strcmp), I(strncmp), I(strncasecmp), I(strcpy), I(strncpy), I(strcat), I(strchr), I(strstr), I(strlcpy),
    I(strtol), I(strtoul), I(strtoll), I(strtoull), I(atoi), I(strerror), I(isblank), I(isspace), I(isupper), I(tolower),
    I(toupper), I(wcscmp), I(sscanf), I(vsscanf), I(vasprintf), I(qsort),
    I(acos), I(acosh), I(asin), I(asinh), I(atan), I(atanh), I(cbrt), I(ceil), I(cos), I(cosh), I(erf), I(erfc), I(exp), I(exp2),
    I(expm1), I(floor), I(lgamma), I(log), I(log10), I(log1p), I(logb), I(nearbyint), I(rint), I(sin), I(sinh), I(sqrt), I(tan),
    I(tanh), I(tgamma), I(atan2), I(fmod), I(hypot), I(nextafter), I(pow), I(remainder), I(ceilf), I(cosf), I(floorf), I(rintf),
    I(sinf), I(sqrtf), I(nextafterf), I(ldexp), I(scalbn), I(scalbnl), I(modf), I(remquo), I(lrint), I(llrint),
    I(__fpclassifyd), I(__isfinite), I(__signbit), I(lrand48), I(srand48),
    I(time), I(gettimeofday), I(mktime), I(strftime), I(nanosleep), I(sched_yield), I(sysconf), I(getpid), I(getenv), I(setlocale),
    I(fopen), I(fclose), I(fread), I(fwrite), I(fseek), I(ftell), I(fputc), I(fputwc), I(fprintf), I(remove), I(rename), I(__errno),
    I(socket), I(bind), I(close), I(fcntl), I(sendto), I(recvfrom), I(recvmsg), I(setsockopt), I(shutdown), I(inet_pton), I(inet_ntop),
    I(pthread_mutex_init), I(pthread_mutex_destroy), I(pthread_mutex_lock), I(pthread_mutex_trylock), I(pthread_mutex_unlock),
    I(pthread_mutexattr_init), I(pthread_mutexattr_settype), I(pthread_mutexattr_destroy), I(pthread_cond_wait),
    I(pthread_cond_timedwait), I(pthread_cond_signal), I(pthread_cond_broadcast), I(pthread_cond_destroy), I(pthread_self),
    I(pthread_equal), I(pthread_detach), I(pthread_join), I(pthread_key_create), I(pthread_key_delete), I(pthread_getspecific),
    I(pthread_setspecific), I(pthread_once),
    I(deflateInit2_), I(deflateBound), I(deflate), I(deflateEnd),
    I(abort), I(exit), I(raise), I(__stack_chk_fail), I(__assert2), I(__cxa_atexit), I(__cxa_finalize), I(dl_unwind_find_exidx),
    I(dlopen), I(dlsym), I(__android_log_write), I(__android_log_vprint), I(__android_log_assert),
};

extern HostFn sles_import(const char *name, uint32_t *data_addr);
uint32_t host_import(const char *name) {
    if (!ctype_ptr) make_tables();
    if (!strcmp(name, "__stack_chk_guard")) return GADDR(&stack_guard);
    if (!strcmp(name, "_ctype_")) return GADDR(&ctype_ptr);
    if (!strcmp(name, "_tolower_tab_")) return GADDR(&lower_ptr);
    if (!strcmp(name, "_toupper_tab_")) return GADDR(&upper_ptr);
    if (!strcmp(name, "__sF")) return GADDR(fake_sf);
    for (size_t i = 0; i < sizeof imps / sizeof imps[0]; i++) if (!strcmp(imps[i].name, name)) return host_addr(imps[i].fn, name);
    uint32_t da = 0; HostFn f = sles_import(name, &da);
    if (da) return da;
    if (f) return host_addr(f, name);
    return 0;
}
