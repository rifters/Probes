/* Runs on Windows (or Wine): hooks generated code the way the probe hooks
   UiCommandLoop, with and without another mod's jump already at the entry. */
#include "../src/direct_hook.h"
#include "MinHook.h"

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

typedef uintptr_t (*TestFn)(void*);
static PVOID volatile original;
static unsigned int calls;

static uintptr_t detour(void* arg) {
    TestFn next = (TestFn)InterlockedCompareExchangePointer(&original, NULL, NULL);
    ++calls;
    return next(arg);
}

/* Same first 13 bytes as UiCommandLoop on build 1317040; returns its argument. */
static const unsigned char clean[] = {
    0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
    0x48,0x89,0xc8,0x41,0x5f,0x41,0x5e,0x41,0x5d,0x41,0x5c,
    0x5f,0x5e,0x5b,0x5d,0xc3
};
/* Stands in for another mod's detour: returns argument + 1. */
static const unsigned char foreign[] = {0x48,0x8d,0x41,0x01,0xc3};

static unsigned char* code;
static void* const arg = (void*)(uintptr_t)0x12345678;

static void unhook(void) {
    CHECK(MH_DisableHook(code) == MH_OK);
    CHECK(MH_RemoveHook(code) == MH_OK);
    CHECK(MH_Uninitialize() == MH_OK);
}

static void expect_chain(const unsigned char* patch, size_t patch_size,
                         enum UiEntryKind kind) {
    struct UiEntryHookInfo info;
    const unsigned int before = calls;
    memset(code, 0x90, 32);
    memcpy(code, patch, patch_size);
    FlushInstructionCache(GetCurrentProcess(), code, 32);
    CHECK(((TestFn)code)(arg) == (uintptr_t)arg + 1);
    CHECK(!InstallUiEntryHook(code, (void*)&detour, &original, &info));
    CHECK(info.kind == kind);
    CHECK(info.existing_destination == (uintptr_t)(code + 0x100));
    CHECK(info.after[0] == 0xe9);
    /* our detour ran, then the other mod's code still ran */
    CHECK(((TestFn)code)(arg) == (uintptr_t)arg + 1 && calls == before + 1);
    unhook();
    CHECK(memcmp(code, patch, patch_size) == 0);
    CHECK(((TestFn)code)(arg) == (uintptr_t)arg + 1 && calls == before + 1);
}

int main(void) {
    struct UiEntryHookInfo info;
    unsigned char patch[16];
    uint64_t absolute;
    int32_t displacement;
    unsigned char* data;

    code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT,
                        PAGE_EXECUTE_READWRITE);
    data = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(code && data);
    memcpy(code + 0x100, foreign, sizeof(foreign));
    absolute = (uint64_t)(uintptr_t)(code + 0x100);

    /* 1. unhooked entry */
    memcpy(code, clean, sizeof(clean));
    FlushInstructionCache(GetCurrentProcess(), code, 4096);
    CHECK(!InstallUiEntryHook(code, (void*)&detour, &original, &info));
    CHECK(info.kind == UI_ENTRY_ORIGINAL && info.existing_destination == 0);
    CHECK(memcmp(info.before, clean, 13) == 0 && info.after[0] == 0xe9);
    CHECK(((TestFn)code)(arg) == (uintptr_t)arg && calls == 1);
    CHECK(((TestFn)code)(arg) == (uintptr_t)arg && calls == 2);
    unhook();
    CHECK(memcmp(code, clean, sizeof(clean)) == 0);

    /* 2. another mod's E9 rel32 jump */
    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xe9;
    displacement = 0x100 - 5;
    memcpy(patch + 1, &displacement, sizeof(displacement));
    expect_chain(patch, 5, UI_ENTRY_REL32_JUMP);

    /* 3. another mod's mov rax, imm64; jmp rax (Quick Deposit style) */
    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0x48; patch[1] = 0xb8; patch[10] = 0xff; patch[11] = 0xe0;
    memcpy(patch + 2, &absolute, sizeof(absolute));
    expect_chain(patch, 13, UI_ENTRY_MOV_RAX_JUMP);

    /* 4. another mod's jmp [rip+0]; imm64 */
    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xff; patch[1] = 0x25;
    memset(patch + 2, 0, 4);
    memcpy(patch + 6, &absolute, sizeof(absolute));
    expect_chain(patch, 14, UI_ENTRY_RIP_INDIRECT_JUMP);

    /* 5. unknown bytes are refused and left untouched */
    memset(code, 0xcc, 32);
    CHECK(InstallUiEntryHook(code, (void*)&detour, &original, &info) != NULL);
    CHECK(info.kind == UI_ENTRY_UNKNOWN && code[0] == 0xcc && code[15] == 0xcc);

    /* 6. a jump into non-executable memory is refused and left untouched */
    memset(code, 0x90, 32);
    code[0] = 0x48; code[1] = 0xb8; code[10] = 0xff; code[11] = 0xe0;
    absolute = (uint64_t)(uintptr_t)data;
    memcpy(code + 2, &absolute, sizeof(absolute));
    CHECK(InstallUiEntryHook(code, (void*)&detour, &original, &info) != NULL);
    CHECK(code[0] == 0x48 && code[10] == 0xff);

    printf("direct hook tests passed (%u detour calls)\n", calls);
    return 0;
}
