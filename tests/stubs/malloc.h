// newlib's <malloc.h> for the host tests: macOS has none (source/assets.c: malloc_trim)
#pragma once
#include <stdlib.h>
static inline int malloc_trim(size_t pad) { (void)pad; return 0; }
