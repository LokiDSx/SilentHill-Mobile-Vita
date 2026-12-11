/* Runtime for the recompiled game library: guest registers, memory access and float helpers.
 * Guest addresses are host addresses (32-bit hosts only: the PSP, or a PC build with -m32). */
#ifndef SH_RT_H
#define SH_RT_H
#include <stdint.h>
#include <string.h>

#if UINTPTR_MAX != 0xFFFFFFFFu
#error "the recompiled code needs 32-bit pointers (build with -m32 on a PC)"
#endif

typedef struct { uint32_t r[16]; uint32_t n, z, c, v; } Cpu;
extern Cpu cpu;
extern uint32_t img_base;                  /* where the library image was loaded */

typedef void (*GuestFn)(void);
typedef struct { uint32_t addr; GuestFn fn; } FuncEnt;   /* addr: image offset (+1 for Thumb) */
typedef struct { const char *name; uint32_t addr; } SymEnt;
extern const FuncEnt sh_func_table[];
extern const int sh_func_count;
extern const SymEnt sh_symbols[];

void rt_dispatch(uint32_t target);         /* indirect call to a guest or host address */
void rt_trap(uint32_t where);
void rt_bad_jump(uint32_t where, uint32_t target);
void H_unsupported(uint32_t where);

#define IMG(x) (img_base + (uint32_t)(x))

/* memory: packed accesses so unaligned addresses can't fault on the PSP */
typedef struct __attribute__((packed)) { uint32_t v; } P32;
typedef struct __attribute__((packed)) { uint16_t v; } P16;
#define LD32(a) (((const P32 *)(uintptr_t)(a))->v)
#define LD16(a) ((uint32_t)((const P16 *)(uintptr_t)(a))->v)
#define LD8(a)  ((uint32_t)*(const uint8_t *)(uintptr_t)(a))
#define ST32(a, x) (((P32 *)(uintptr_t)(a))->v = (uint32_t)(x))
#define ST16(a, x) (((P16 *)(uintptr_t)(a))->v = (uint16_t)(x))
#define ST8(a, x)  (*(uint8_t *)(uintptr_t)(a) = (uint8_t)(x))

/* registers live in locals inside a function and in `cpu` across calls */
#define ENTER \
    uint32_t r0 = cpu.r[0], r1 = cpu.r[1], r2 = cpu.r[2], r3 = cpu.r[3], r4 = cpu.r[4], r5 = cpu.r[5], \
             r6 = cpu.r[6], r7 = cpu.r[7], r8 = cpu.r[8], r9 = cpu.r[9], r10 = cpu.r[10], r11 = cpu.r[11], \
             r12 = cpu.r[12], sp = cpu.r[13], lr = cpu.r[14]; \
    uint32_t N = 0, Z = 0, C = 0, V = 0, jt_ = 0; const uint32_t elr_ = rt_fall_elr ? rt_take_elr() : lr; \
    (void)N; (void)Z; (void)C; (void)V; (void)jt_; (void)elr_; (void)r4; (void)r5; (void)r6; (void)r7; \
    (void)r8; (void)r9; (void)r10; (void)r11; (void)r12

#define SAVE_ARGS cpu.r[0] = r0; cpu.r[1] = r1; cpu.r[2] = r2; cpu.r[3] = r3; cpu.r[12] = r12; cpu.r[13] = sp
#define SYNC_OUT(ret) do { lr = IMG(ret); SAVE_ARGS; cpu.r[14] = lr; } while (0)
#define SYNC_OUT_LR do { SAVE_ARGS; cpu.r[14] = lr; } while (0)
#define SYNC_IN do { r0 = cpu.r[0]; r1 = cpu.r[1]; r2 = cpu.r[2]; r3 = cpu.r[3]; r12 = cpu.r[12]; sp = cpu.r[13]; } while (0)
#define RETURN do { cpu.r[0] = r0; cpu.r[1] = r1; cpu.r[2] = r2; cpu.r[3] = r3; cpu.r[13] = sp; return; } while (0)
/* a jump that leaves the function: the callee's results are already in cpu */
#define TAILCALL(f) do { SAVE_ARGS; cpu.r[14] = lr; f(); return; } while (0)
/* the next piece of a function that was split in two: it returns where the first piece would have */
extern uint32_t rt_fall_elr;
static inline uint32_t rt_take_elr(void) { uint32_t e = rt_fall_elr; rt_fall_elr = 0; return e; }
#define FALLTHROUGH(f) do { SAVE_ARGS; cpu.r[14] = lr; rt_fall_elr = elr_ ? elr_ : 1; f(); return; } while (0)
#define DISPATCH(t) rt_dispatch(t)
#define BX(t) do { uint32_t bt_ = (t); if ((bt_ | 1) == (elr_ | 1)) RETURN; SAVE_ARGS; cpu.r[14] = lr; rt_dispatch(bt_); return; } while (0)
#define JUMP(t) do { jt_ = (uint32_t)(t) & ~1u; if (jt_ == (elr_ & ~1u)) RETURN; goto computed; } while (0)
#define BAD_JUMP(t) rt_bad_jump(0, t)
#define TRAP(a) rt_trap(a)

/* float helpers (the library uses the soft-float calling convention) */
static inline float u2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static inline uint64_t r64(uint32_t lo, uint32_t hi) { return ((uint64_t)hi << 32) | lo; }
static inline double r2d(uint32_t lo, uint32_t hi) { uint64_t u = r64(lo, hi); double d; memcpy(&d, &u, 8); return d; }
static inline uint32_t d2lo(double d) { uint64_t u; memcpy(&u, &d, 8); return (uint32_t)u; }
static inline uint32_t d2hi(double d) { uint64_t u; memcpy(&u, &d, 8); return (uint32_t)(u >> 32); }
static inline float fdiv(float a, float b) { return a / b; }
static inline double ddiv(double a, double b) { return a / b; }
/* float -> int like the ARM library: truncate, saturate, NaN -> 0 */
static inline int32_t f2i(float f) { if (f != f) return 0; if (f >= 2147483647.0f) return 0x7FFFFFFF; if (f <= -2147483648.0f) return (int32_t)0x80000000u; return (int32_t)f; }
static inline uint32_t f2ui(float f) { if (!(f > 0)) return 0; if (f >= 4294967295.0f) return 0xFFFFFFFFu; return (uint32_t)f; }
static inline int32_t d2i(double f) { if (f != f) return 0; if (f >= 2147483647.0) return 0x7FFFFFFF; if (f <= -2147483648.0) return (int32_t)0x80000000u; return (int32_t)f; }
static inline uint32_t d2ui(double f) { if (!(f > 0)) return 0; if (f >= 4294967295.0) return 0xFFFFFFFFu; return (uint32_t)f; }
static inline uint64_t d2ul(double f) { if (!(f > 0)) return 0; if (f >= 18446744073709551615.0) return ~0ull; return (uint64_t)f; }
static inline int fcmp3(float a, float b, int unord) { if (a < b) return -1; if (a > b) return 1; if (a == b) return 0; return unord; }
static inline int dcmp3(double a, double b, int unord) { if (a < b) return -1; if (a > b) return 1; if (a == b) return 0; return unord; }
/* flags as left by __aeabi_cfcmple: Z equal, C clear when less, unordered: C set, Z clear */
static inline void fflags(float a, float b, uint32_t *n, uint32_t *z, uint32_t *c, uint32_t *v) {
    if (a < b) { *n = 1; *z = 0; *c = 0; *v = 0; } else if (a == b) { *n = 0; *z = 1; *c = 1; *v = 0; }
    else if (a > b) { *n = 0; *z = 0; *c = 1; *v = 0; } else { *n = 0; *z = 0; *c = 1; *v = 1; }
}
static inline void dflags(double a, double b, uint32_t *n, uint32_t *z, uint32_t *c, uint32_t *v) {
    if (a < b) { *n = 1; *z = 0; *c = 0; *v = 0; } else if (a == b) { *n = 0; *z = 1; *c = 1; *v = 0; }
    else if (a > b) { *n = 0; *z = 0; *c = 1; *v = 0; } else { *n = 0; *z = 0; *c = 1; *v = 1; }
}
static inline int32_t sdiv(int32_t a, int32_t b) { if (!b) return 0; if (b == -1) return (int32_t)(0u - (uint32_t)a); return a / b; }
static inline uint32_t udiv(uint32_t a, uint32_t b) { return b ? a / b : 0; }

#endif
