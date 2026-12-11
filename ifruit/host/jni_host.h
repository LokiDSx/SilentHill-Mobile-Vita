#ifndef JNI_HOST_H
#define JNI_HOST_H
#include <stdint.h>
enum { J_CLASS = 1, J_STRING, J_ARRAY, J_OBJ };
typedef struct JObj { int kind, global, refs, len, elem; const char *cls; char *str; uint8_t *data; void *impl; } JObj;
typedef union { int32_t i; int64_t l; float f; double d; } JVal;
typedef void (*JFn)(uint32_t self, JVal *a, JVal *ret);   /* self: object, or the class for statics / constructors */
JObj *jo(uint32_t h);
uint32_t jni_obj(const char *cls, void *impl);
uint32_t jni_string(const char *s);
uint32_t jni_array(int elem, int n, const void *d);
const char *jni_str(uint32_t h);
void jni_register(const char *cls, const char *name, const char *sig, JFn fn, int is_static);
void jni_release_locals(void);
int jni_get_field(uint32_t obj, const char *name, JVal *out);
uint32_t jni_vm_addr(void);
#endif
