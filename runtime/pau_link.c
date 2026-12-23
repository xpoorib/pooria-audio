/* Adds the audio natives to those of the program this is linked into.
 * PAU_NEXT_FIND names the lookup that was there before. */
#include "pau_natives.h"

#ifndef PAU_NEXT_FIND
#define PAU_NEXT_FIND por_core_native_find
#endif
const NativeEntry *PAU_NEXT_FIND(const char *name);

const NativeEntry *native_find(const char *name) {
  const NativeEntry *e = pau_native_find(name);
  return e ? e : PAU_NEXT_FIND(name);
}
