#include "callsite.h"

#include <string.h>

int IsExpectedUiCommandLoopCallsite(const unsigned char* prefix,
                                    const unsigned char* instruction,
                                    uintptr_t call_address,
                                    uintptr_t expected_target) {
    static const unsigned char expected_prefix[] = {0x48, 0x8b, 0xce};
    static const unsigned char expected_call[] = {0xe8, 0xa7, 0xf6, 0xff, 0xff};
    int32_t displacement;
    uintptr_t target;

    if (!prefix || !instruction ||
        memcmp(prefix, expected_prefix, sizeof(expected_prefix)) != 0 ||
        memcmp(instruction, expected_call, sizeof(expected_call)) != 0)
        return 0;
    memcpy(&displacement, instruction + 1, sizeof(displacement));
    target = call_address + sizeof(expected_call) + (intptr_t)displacement;
    return target == expected_target;
}
