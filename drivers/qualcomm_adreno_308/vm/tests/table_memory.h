#pragma once
#include <stdlib.h>
#ifdef _WIN32
#include <malloc.h>
#define table_alloc(bytes) _aligned_malloc((bytes), 4096)
#define table_free(ptr) _aligned_free(ptr)
#else
#define table_alloc(bytes) aligned_alloc(4096, (bytes))
#define table_free(ptr) free(ptr)
#endif
