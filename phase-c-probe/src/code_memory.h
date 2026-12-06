#ifndef PHASE_C_CODE_MEMORY_H
#define PHASE_C_CODE_MEMORY_H

#include <windows.h>
#include <stdint.h>

/* Copies bytes of this process without faulting; 0 if any are unreadable. */
int CodeCopy(uintptr_t address, void* output, SIZE_T length);
/* Whether address lies in committed, executable memory. */
int CodeIsExecutable(uintptr_t address);

#endif
