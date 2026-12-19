#ifndef MU_NK_CFG_H
#define MU_NK_CFG_H

/* Shared Nuklear configuration: every TU including nuklear.h MUST include this header. */
#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_STANDARD_IO
#define NK_INCLUDE_STANDARD_VARARGS
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
#define NK_INCLUDE_FONT_BAKING
#define NK_INCLUDE_DEFAULT_FONT

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#include "external/nuklear/nuklear.h"
#pragma GCC diagnostic pop

#endif /* MU_NK_CFG_H */
