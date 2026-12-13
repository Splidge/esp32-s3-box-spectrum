#pragma once
#include <assert.h>
#include <stdlib.h>
#define MALLOC_CAP_INTERNAL 0
#define MALLOC_CAP_8BIT 0
#define heap_caps_calloc(n, s, c) calloc(n, s)
