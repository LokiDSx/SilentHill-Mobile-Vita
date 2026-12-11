/* PC test harness for the iFruit port */
#include "host.h"
#include "jni_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
static const char *dir = "data";
void host_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
void host_fatal(const char *fmt, ...) { va_list ap; va_start(ap, fmt); fprintf(stderr, "FATAL: "); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); exit(1); }
uint32_t host_time_ms(void) { static struct timeval t0; struct timeval t; gettimeofday(&t, 0); if (!t0.tv_sec) t0 = t; return (uint32_t)((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_usec - t0.tv_usec) / 1000); }
const char *host_data_dir(void) { return dir; }
void host_mkdir(const char *p) { mkdir(p, 0755); }
extern void hal_init(void);
int main(int argc, char **argv) {
    if (argc > 1) dir = argv[1];
    jni_init(); hal_init();
    char p[600]; snprintf(p, sizeof p, "%s/libifruit.so", dir);
    if (rt_load(p)) { host_log("cannot load %s", p); return 1; }
    uint32_t env = jni_env_addr();
    uint32_t aw = jni_obj("com/rockstargames/hal/ActivityWrapper", NULL);
    uint32_t f;
    #define CALL(sym, ...) do { f = guest_sym("Java_com_rockstargames_hal_ActivityWrapper_" sym); if (f) guest_call(f, __VA_ARGS__); jni_release_locals(); } while (0)
    CALL("setUserAgent", 3, env, aw, jni_string("Mozilla/5.0 (Linux; Android 4.4)"));
    CALL("setVersionNumber", 3, env, aw, jni_string("1.10.40.4"));
    CALL("setCurrentScreenSize", 4, env, aw, 320, 480);
    host_log("--- main");
    CALL("main", 2, env, aw);
    host_log("--- main returned");
    for (int i = 0; i < 30; i++) CALL("runUpdateCallback", 2, env, aw);
    return 0;
}
