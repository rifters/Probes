#ifndef PHASE_C_CALLSITE_H
#define PHASE_C_CALLSITE_H

#include <stdint.h>

int IsExpectedUiCommandLoopCallsite(const unsigned char* prefix,
                                    const unsigned char* instruction,
                                    uintptr_t call_address,
                                    uintptr_t expected_target);

#endif
