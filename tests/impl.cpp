// The one translation unit that holds the library implementation (and, because stormsynth_c.h sits next to
// stormsynth.h, the C API). Everything else in tests/ only includes the header.
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"
