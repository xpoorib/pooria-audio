#ifndef PAU_NATIVES_H
#define PAU_NATIVES_H
/* The seam between the POORIA VM and this runtime. A host program compiles the
 * language's natives.c with -Dnative_find=<other name>, and defines its own
 * native_find() that asks pau_native_find() first. See runtime/pau_link.c. */
#include "vm.h"

#include "pau.h"

const NativeEntry *pau_native_find(const char *name);
void pau_set_render(const char *path, double seconds); /* operator: --render */
void pau_set_output(const char *device, int latency_ms);
#endif
