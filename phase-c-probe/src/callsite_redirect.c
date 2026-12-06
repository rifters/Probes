#include "callsite_redirect.h"
#include "code_memory.h"

#include <string.h>

#define RELAY_SLOT_SIZE 16u

static void* allocate_near(uintptr_t target) {
    SYSTEM_INFO info;
    uintptr_t center, distance;
    GetSystemInfo(&info);
    if (!info.dwAllocationGranularity) return NULL;
    center = target - target % info.dwAllocationGranularity;
    for (distance = 0; distance < 0x70000000u;
         distance += info.dwAllocationGranularity) {
        uintptr_t candidates[2];
        unsigned int i;
        candidates[0] = center <= UINTPTR_MAX - distance ? center + distance : 0;
        candidates[1] = center >= distance ? center - distance : 0;
        for (i = 0; i < 2; ++i) {
            void* allocation;
            if (!candidates[i]) continue;
            allocation = VirtualAlloc((void*)candidates[i], info.dwPageSize,
                                      MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (allocation) return allocation;
        }
    }
    return NULL;
}

static const char* inspect_call(struct CallRedirect* call, uintptr_t expected_target) {
    int32_t displacement;
    call->previous_target = 0;
    call->chained = 0;
    memset(call->before, 0, sizeof(call->before));
    if (!call->site || !call->detour || !call->previous)
        return "call site is not configured";
    if (!CodeCopy(call->site, call->before, sizeof(call->before)))
        return "call site is unreadable";
    if (call->before[0] != 0xe8)
        return "no call instruction at this address; left untouched";
    /* The 4-byte target is swapped in one step, which needs it in one cache line. */
    if (((call->site + 1) & 63u) > 60u)
        return "call target bytes cross a cache line; left untouched";
    memcpy(&displacement, call->before + 1, sizeof(displacement));
    call->previous_target = call->site + 5 + (uintptr_t)(intptr_t)displacement;
    if (call->previous_target != expected_target) {
        if (!CodeIsExecutable(call->previous_target))
            return "call leads to a non-executable address; left untouched";
        call->chained = 1;
    }
    return NULL;
}

static const char* patch_call(struct CallRedirect* call, uintptr_t relay) {
    const intptr_t delta = (intptr_t)relay - (intptr_t)(call->site + 5);
    unsigned char now[5];
    DWORD old_protection, ignored;
    int32_t displacement, readback = 0;

    if (delta < INT32_MIN || delta > INT32_MAX)
        return "relay is out of range for this call";
    displacement = (int32_t)delta;
    if (!VirtualProtect((void*)(call->site + 1), sizeof(displacement),
                        PAGE_EXECUTE_READWRITE, &old_protection))
        return "could not make the call target writable";
    if (!CodeCopy(call->site, now, sizeof(now)) ||
        memcmp(now, call->before, sizeof(now)) != 0) {
        VirtualProtect((void*)(call->site + 1), sizeof(displacement),
                       old_protection, &ignored);
        return "call changed while preparing the redirect";
    }
    InterlockedExchangePointer(call->previous, (PVOID)call->previous_target);
    InterlockedExchange((LONG volatile*)(call->site + 1), (LONG)displacement);
    VirtualProtect((void*)(call->site + 1), sizeof(displacement), old_protection,
                   &ignored);
    FlushInstructionCache(GetCurrentProcess(), (void*)call->site, sizeof(now));
    if (!CodeCopy(call->site + 1, &readback, sizeof(readback)) ||
        readback != displacement)
        return "redirect did not read back";
    return NULL;
}

size_t RedirectCalls(struct CallRedirect* calls, size_t count,
                     uintptr_t expected_target) {
    unsigned char* relays = NULL;
    DWORD ignored;
    size_t i, usable = 0, redirected = 0;

    if (!calls || count > CALL_REDIRECT_MAX) return 0;
    for (i = 0; i < count; ++i) {
        calls[i].error = inspect_call(&calls[i], expected_target);
        if (!calls[i].error) {
            if (!relays) relays = (unsigned char*)allocate_near(calls[i].site);
            ++usable;
        }
    }
    if (!usable) return 0;
    if (!relays) {
        for (i = 0; i < count; ++i)
            if (!calls[i].error)
                calls[i].error = "could not allocate a relay near the game code";
        return 0;
    }
    for (i = 0; i < count; ++i) { /* mov rax, detour; jmp rax */
        unsigned char* slot = relays + i * RELAY_SLOT_SIZE;
        const uintptr_t detour = (uintptr_t)calls[i].detour;
        memset(slot, 0xcc, RELAY_SLOT_SIZE);
        slot[0] = 0x48; slot[1] = 0xb8;
        memcpy(slot + 2, &detour, sizeof(detour));
        slot[10] = 0xff; slot[11] = 0xe0;
    }
    if (!VirtualProtect(relays, count * RELAY_SLOT_SIZE, PAGE_EXECUTE_READ, &ignored)) {
        VirtualFree(relays, 0, MEM_RELEASE);
        for (i = 0; i < count; ++i)
            if (!calls[i].error)
                calls[i].error = "could not make the relay executable";
        return 0;
    }
    FlushInstructionCache(GetCurrentProcess(), relays, count * RELAY_SLOT_SIZE);
    for (i = 0; i < count; ++i) {
        if (calls[i].error) continue;
        calls[i].error = patch_call(&calls[i], (uintptr_t)(relays + i * RELAY_SLOT_SIZE));
        if (!calls[i].error) ++redirected;
    }
    return redirected;
}
