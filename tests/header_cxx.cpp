// The public header must also be includable from C++ (extern "C" guard, no C-only constructs).
#include <nogfx/nogfx.h>

nogfx_access nogfx_test_access_mask()
{
    return NOGFX_ACCESS_SHADER_READ | NOGFX_ACCESS_HOST_READ;
}
