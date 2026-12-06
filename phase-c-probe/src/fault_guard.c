#include "fault_guard.h"

/* Plain register-restoring setjmp/longjmp: no SEH unwinding through game frames. */
#define __USE_MINGW_SETJMP_NON_SEH
#include <setjmp.h>

typedef uintptr_t (*GuardedFn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static jmp_buf guard_jump;
static volatile LONG guard_thread; /* thread inside a guarded call, or 0 */
static volatile LONG guard_faults;
static PVOID guard_handle;

static void __attribute__((noreturn)) guard_resume(void) {
    longjmp(guard_jump, 1);
}

static LONG CALLBACK guard_filter(EXCEPTION_POINTERS* info) {
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if ((DWORD)InterlockedCompareExchange(&guard_thread, 0, 0) != GetCurrentThreadId())
        return EXCEPTION_CONTINUE_SEARCH;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR &&
        code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_PRIV_INSTRUCTION &&
        code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != EXCEPTION_DATATYPE_MISALIGNMENT)
        return EXCEPTION_CONTINUE_SEARCH;
    InterlockedExchange(&guard_thread, 0);
    InterlockedIncrement(&guard_faults);
    /* Leave the dispatcher normally, then continue in guard_resume on this stack. */
    info->ContextRecord->Rip = (DWORD64)(uintptr_t)&guard_resume;
    info->ContextRecord->Rsp =
        ((info->ContextRecord->Rsp - 0x100) & ~(DWORD64)0xf) - 8;
    info->ContextRecord->EFlags &= ~(DWORD)0x400;
    return EXCEPTION_CONTINUE_EXECUTION;
}

int FaultGuardInstall(void) {
    if (!guard_handle) guard_handle = AddVectoredExceptionHandler(1, guard_filter);
    return guard_handle != NULL;
}

__attribute__((noinline))
int FaultGuardCall4(uintptr_t function, uintptr_t a, uintptr_t b, uintptr_t c,
                    uintptr_t d, uintptr_t* result) {
    volatile uintptr_t value = 0;
    if (!guard_handle || !function) {
        *result = 0;
        return 0;
    }
    if (setjmp(guard_jump)) {
        *result = 0;
        return 0;
    }
    InterlockedExchange(&guard_thread, (LONG)GetCurrentThreadId());
    value = ((GuardedFn)function)(a, b, c, d);
    InterlockedExchange(&guard_thread, 0);
    *result = value;
    return 1;
}

LONG FaultGuardFaults(void) {
    return InterlockedCompareExchange(&guard_faults, 0, 0);
}
