/* The com.rockstargames.hal Java classes, in C. */
#include "host.h"
#include "jni_host.h"
#include <stdio.h>
#include <string.h>
int jni_get_field(uint32_t obj, const char *name, JVal *out) { (void)obj; (void)name; out->l = 0; return 0; }
void hal_init(void) { }
