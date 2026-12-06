/* Runs on Windows (or Wine): redirects `call rel32` instructions in generated
   code, with and without another mod's redirect already in place. */
#include "../src/callsite_redirect.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("FAILED line %d: %s\n", __LINE__, #condition); \
            exit(1); \
        } \
    } while (0)

typedef uintptr_t (*Fn4)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
typedef uintptr_t (*Stub)(void);

static unsigned target_calls, foreign_calls, detour_calls[4];
static PVOID volatile previous[4];

static uintptr_t real_target(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) {
    ++target_calls;
    return a + b + c + d;
}
static uintptr_t foreign_hook(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) {
    ++foreign_calls;
    return real_target(a, b, c, d) + 1000;
}
#define DETOUR(n) \
    static uintptr_t detour_##n(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) { \
        ++detour_calls[n]; \
        return ((Fn4)InterlockedCompareExchangePointer(&previous[n], NULL, NULL))(a, b, c, d); \
    }
DETOUR(0) DETOUR(1) DETOUR(2) DETOUR(3)

static unsigned char* code;

static void jump_stub(unsigned char* at, void* destination) { /* mov rax, imm; jmp rax */
    at[0] = 0x48; at[1] = 0xb8;
    memcpy(at + 2, &destination, 8);
    at[10] = 0xff; at[11] = 0xe0;
}

/* sub rsp,28; mov ecx,1; mov edx,2; mov r8d,3; mov r9d,4; call target; add rsp,28; ret */
static uintptr_t caller_stub(unsigned char* at, unsigned char* target) {
    static const unsigned char head[] = {
        0x48,0x83,0xec,0x28, 0xb9,1,0,0,0, 0xba,2,0,0,0,
        0x41,0xb8,3,0,0,0, 0x41,0xb9,4,0,0,0
    };
    static const unsigned char tail[] = {0x48,0x83,0xc4,0x28,0xc3};
    unsigned char* call = at + sizeof(head);
    const int32_t displacement = (int32_t)(target - (call + 5));
    memcpy(at, head, sizeof(head));
    call[0] = 0xe8;
    memcpy(call + 1, &displacement, 4);
    memcpy(call + 5, tail, sizeof(tail));
    return (uintptr_t)call;
}

int main(void) {
    struct CallRedirect calls[4];
    unsigned char* data;
    unsigned char saved[5];
    int32_t displacement;

    code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    data = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(code && data);
    jump_stub(code + 0x000, (void*)&real_target);  /* the function all calls expect */
    jump_stub(code + 0x040, (void*)&foreign_hook); /* another mod's hook */
    memset(calls, 0, sizeof(calls));
    calls[0].site = caller_stub(code + 0x100, code + 0x000); /* plain call */
    calls[1].site = caller_stub(code + 0x140, code + 0x040); /* already redirected */
    calls[2].site = (uintptr_t)(code + 0x180);               /* not a call */
    memset(code + 0x180, 0x90, 16);
    calls[3].site = caller_stub(code + 0x1c0, code + 0x000); /* call into data */
    displacement = (int32_t)(data - ((unsigned char*)calls[3].site + 5));
    memcpy((unsigned char*)calls[3].site + 1, &displacement, 4);
    memcpy(saved, (void*)calls[3].site, 5);
    calls[0].detour = (void*)&detour_0; calls[0].previous = &previous[0];
    calls[1].detour = (void*)&detour_1; calls[1].previous = &previous[1];
    calls[2].detour = (void*)&detour_2; calls[2].previous = &previous[2];
    calls[3].detour = (void*)&detour_3; calls[3].previous = &previous[3];
    FlushInstructionCache(GetCurrentProcess(), code, 4096);

    CHECK(((Stub)(code + 0x100))() == 10 && target_calls == 1);
    CHECK(((Stub)(code + 0x140))() == 1010 && foreign_calls == 1);

    CHECK(RedirectCalls(calls, 4, (uintptr_t)code) == 2);
    CHECK(!calls[0].error && !calls[0].chained);
    CHECK(calls[0].previous_target == (uintptr_t)code);
    CHECK(!calls[1].error && calls[1].chained);
    CHECK(calls[1].previous_target == (uintptr_t)(code + 0x040));
    CHECK(calls[2].error && code[0x180] == 0x90);
    CHECK(calls[3].error && memcmp(saved, (void*)calls[3].site, 5) == 0);

    /* arguments and return value pass through; the other mod still runs */
    CHECK(((Stub)(code + 0x100))() == 10 && detour_calls[0] == 1 && target_calls == 3);
    CHECK(((Stub)(code + 0x140))() == 1010 && detour_calls[1] == 1 && foreign_calls == 2);
    CHECK(detour_calls[2] == 0 && detour_calls[3] == 0);

    CHECK(RedirectCalls(calls, CALL_REDIRECT_MAX + 1, (uintptr_t)code) == 0);
    printf("call redirect tests passed\n");
    return 0;
}
