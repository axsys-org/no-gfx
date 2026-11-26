/* Compiled with -std=c99 -Wpedantic -Werror and no SDL on the include path: a consumer of
 * shrine/input.h needs nothing else. */
#include <shrine/input.h>

si_range shrine_test_no_range(void);
si_range shrine_test_no_range(void)
{
    return si_no_range();
}
