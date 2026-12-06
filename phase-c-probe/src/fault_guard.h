#ifndef PHASE_C_FAULT_GUARD_H
#define PHASE_C_FAULT_GUARD_H

#include <windows.h>
#include <stdint.h>

/* Registers the handler that lets a guarded call fail instead of crashing. */
int FaultGuardInstall(void);

/* Calls function(a, b, c, d) on the current thread. Returns 1 and the result,
   or 0 if the call hit an access violation or similar fault; the frames of the
   faulting call are abandoned. One thread at a time may be inside a guarded call. */
int FaultGuardCall4(uintptr_t function, uintptr_t a, uintptr_t b, uintptr_t c,
                    uintptr_t d, uintptr_t* result);

LONG FaultGuardFaults(void);

#endif
