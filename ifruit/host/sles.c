/* OpenSL ES for the app's sound effects (to be filled in): for now the engine reports "not supported". */
#include "host.h"
#include <string.h>
static uint32_t iid_engine, iid_play, iid_volume, iid_bq;
void H_slCreateEngine(void) { host_log("slCreateEngine: sound not available yet"); RET(12); }
HostFn sles_import(const char *name, uint32_t *data_addr) {
    *data_addr = 0;
    if (!strcmp(name, "SL_IID_ENGINE")) { *data_addr = GADDR(&iid_engine); return 0; }
    if (!strcmp(name, "SL_IID_PLAY")) { *data_addr = GADDR(&iid_play); return 0; }
    if (!strcmp(name, "SL_IID_VOLUME")) { *data_addr = GADDR(&iid_volume); return 0; }
    if (!strcmp(name, "SL_IID_ANDROIDSIMPLEBUFFERQUEUE")) { *data_addr = GADDR(&iid_bq); return 0; }
    if (!strcmp(name, "slCreateEngine")) return H_slCreateEngine;
    return 0;
}
