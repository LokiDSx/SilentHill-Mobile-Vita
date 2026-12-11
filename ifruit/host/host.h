/* Host side of the port: what the recompiled library calls (libc, OpenGL ES, JNI) and the platform. */
#ifndef SH_HOST_H
#define SH_HOST_H
#include "rt.h"
#include <stdint.h>

typedef void (*HostFn)(void);
uint32_t host_addr(HostFn f, const char *name);   /* a guest-callable address for a host function */
uint32_t host_import(const char *name);           /* address for an imported symbol (0: unknown) */
uint32_t guest_call(uint32_t addr, int n, ...);   /* call guest code; returns r0 */
uint32_t guest_sym(const char *name);
int rt_load(const char *path);

/* argument i of the current host call (AAPCS: r0-r3, then the stack) */
static inline uint32_t ARG(int i) { return i < 4 ? cpu.r[i] : LD32(cpu.r[13] + 4u * (uint32_t)(i - 4)); }
static inline float ARGF(int i) { return u2f(ARG(i)); }
#define RET(x) (cpu.r[0] = (uint32_t)(x))
#define RETF(x) (cpu.r[0] = f2u((float)(x)))
#define PTR(a) ((void *)(uintptr_t)(a))
#define GADDR(p) ((uint32_t)(uintptr_t)(p))

/* guest printf-style formatting; args start at word index `first` */
int guest_format(char *out, int cap, const char *fmt, int first);
int guest_vformat(char *out, int cap, const char *fmt, uint32_t va);   /* va_list = pointer to the words */

/* platform services (per host: PC test harness, PSP) */
void host_log(const char *fmt, ...);
void host_fatal(const char *fmt, ...);
uint32_t host_time_ms(void);
const char *host_data_dir(void);

/* JNI emulation */
uint32_t jni_env_addr(void);
void jni_init(void);
void host_mkdir(const char *path);

/* OpenGL ES layer */
void gles_register(void);
#endif
