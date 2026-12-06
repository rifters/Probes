#include "../src/callsite.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

int main(void) {
    const uintptr_t base = UINT64_C(0x140000000);
    const uintptr_t call_address = base + UINT64_C(0x008574b4);
    const uintptr_t target = base + UINT64_C(0x00856b60);
    /* UiCommandLoop context from the uploaded 0.1.7 diagnostic, call at +8. */
    unsigned char context[] = {
        0xe8, 0x7f, 0x50, 0x20, 0x00, 0x48, 0x8b, 0xce,
        0xe8, 0xa7, 0xf6, 0xff, 0xff, 0x48, 0x8b, 0x86,
        0xe0, 0x58, 0x03, 0x00, 0x48, 0x85, 0xc0, 0x74
    };
    unsigned char* prefix = context + 5;
    unsigned char* instruction = context + 8;
    const unsigned char view_init_prefix[] = {0x4c, 0x8b, 0xe1};

    assert(IsExpectedUiCommandLoopCallsite(prefix, instruction,
                                            call_address, target));
    assert(IsExpectedUiCommandLoopCallsite(prefix, instruction,
                                            call_address + UINT64_C(0x10000000),
                                            target + UINT64_C(0x10000000)));
    assert(!IsExpectedUiCommandLoopCallsite(view_init_prefix, instruction,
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
