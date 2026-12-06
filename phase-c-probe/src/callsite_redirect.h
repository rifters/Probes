#ifndef PHASE_C_CALLSITE_REDIRECT_H
#define PHASE_C_CALLSITE_REDIRECT_H

#include <windows.h>
#include <stddef.h>
#include <stdint.h>

#define CALL_REDIRECT_MAX 16

struct CallRedirect {
    /* in */
    uintptr_t site;           /* address of the E8 opcode of a `call rel32` */
    void* detour;
    PVOID volatile* previous; /* receives what the call led to before */
    /* out */
    unsigned char before[5];
    uintptr_t previous_target;
    int chained;              /* the call already led somewhere other than expected_target */
    const char* error;        /* NULL once redirected */
};

/* Points each call at its detour through a relay allocated nearby. A call that
   another mod already redirected keeps that mod in the chain: *previous is then
   that mod's target. Calls that cannot be redirected are left untouched with
   error set. Returns how many calls were redirected. */
size_t RedirectCalls(struct CallRedirect* calls, size_t count,
                     uintptr_t expected_target);

#endif
