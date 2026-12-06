#include "../src/callsite.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

int main(void) {
    const uintptr_t base = UINT64_C(0x140000000);
    const uintptr_t call_address = base + UINT64_C(0x008574b4);
    const uintptr_t target = base + UINT64_C(0x00856b60);
    unsigned char prefix[] = {0x4c, 0x8b, 0xe1};
    unsigned char instruction[] = {0xe8, 0xa7, 0xf6, 0xff, 0xff};

    assert(IsExpectedUiCommandLoopCallsite(prefix, instruction,
                                            call_address, target));
    assert(!IsExpectedUiCommandLoopCallsite(prefix, instruction,
                                             call_address, target + 1));

    instruction[1] = 0xa8;
    assert(!IsExpectedUiCommandLoopCallsite(prefix, instruction,
                                             call_address, target));
    instruction[1] = 0xa7;

    prefix[2] = 0xcf;
    assert(!IsExpectedUiCommandLoopCallsite(prefix, instruction,
                                             call_address, target));
    assert(!IsExpectedUiCommandLoopCallsite(NULL, instruction,
                                             call_address, target));
    assert(!IsExpectedUiCommandLoopCallsite(prefix, NULL,
                                             call_address, target));
    return 0;
}
