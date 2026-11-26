/* Compiled with -std=c99 -Wpedantic -Werror and no HarfBuzz on the include path: a consumer of
 * shrine/font.h needs nothing else. */
#include <shrine/font.h>

sf_tag shrine_test_tag(void);
sf_tag shrine_test_tag(void)
{
    return SF_TAG('L', 'a', 't', 'n');
}
