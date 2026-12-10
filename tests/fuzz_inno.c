#include <stddef.h>
#include <stdint.h>

#include "../runtime/inno.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    (void)inno_fuzz_parse_bytes(data, size);
    return 0;
}
