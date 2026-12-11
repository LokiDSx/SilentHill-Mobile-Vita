/* Functions the library refers to that are not provided: C++ exception unwinding (the app only
 * throws on fatal errors) and a symbol whose code was not found. */
#include "host.h"
void H__Unwind_Resume(void) { host_fatal("The app stopped (C++ exception resume)."); }
void H__Unwind_RaiseException(void) { host_fatal("The app stopped (C++ exception)."); }
void H__Unwind_DeleteException(void) { }
void H__ZN14animation_data14gen_eating_xmlEv(void) { host_log("animation_data::gen_eating_xml not available"); }
