/* Compiled with -std=c99 -Wpedantic -Werror: proves the public header is strict C99. */
#include <nogfx/nogfx.h>

/* Touch the 64-bit flag macros and the inline helpers so they are actually instantiated. */
nogfx_stage nogfx_test_stage_mask(void);
nogfx_stage nogfx_test_stage_mask(void)
{
    return NOGFX_STAGE_COMPUTE | NOGFX_STAGE_ALL_COMMANDS;
}

nogfx_gpu_range nogfx_test_range(const nogfx_gpu_heap* heap);
nogfx_gpu_range nogfx_test_range(const nogfx_gpu_heap* heap)
{
    return nogfx_gpu_heap_range(heap);
}
