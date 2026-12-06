#include "direct_hook.h"
#include "MinHook.h"

#include <string.h>

static int copy_memory(uintptr_t address, void* output, SIZE_T length) {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), (void*)address, output, length,
                             &copied) && copied == length;
}

static int executable_destination(uintptr_t address) {
    MEMORY_BASIC_INFORMATION memory;
    DWORD protection;
    if (!VirtualQuery((void*)address, &memory, sizeof(memory)) ||
        memory.State != MEM_COMMIT ||
        (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return 0;
    protection = memory.Protect & 0xff;
    return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
           protection == PAGE_EXECUTE_READWRITE ||
           protection == PAGE_EXECUTE_WRITECOPY;
}

const char* InstallUiEntryHook(void* target, void* detour,
                               PVOID volatile* original,
                               struct UiEntryHookInfo* info) {
    const uintptr_t address = (uintptr_t)target;
    unsigned char recheck[UI_ENTRY_SNAPSHOT_SIZE];
    void* trampoline = NULL;
    const char* error = NULL;
    MH_STATUS status;

    memset(info, 0, sizeof(*info));
    if (!copy_memory(address, info->before, sizeof(info->before)))
        return "UiCommandLoop entry unreadable";
    info->kind = DecodeUiEntry(info->before, sizeof(info->before), address,
                               &info->existing_destination);
    if (info->kind == UI_ENTRY_UNKNOWN)
        return "UiCommandLoop entry bytes are not recognized; not overwriting them";
    if (info->kind != UI_ENTRY_ORIGINAL &&
        ((info->existing_destination >= address &&
          info->existing_destination < address + UI_ENTRY_SNAPSHOT_SIZE) ||
         !executable_destination(info->existing_destination)))
        return "existing UiCommandLoop hook leads to a non-executable address";

    status = MH_Initialize();
    if (status != MH_OK) return MH_StatusToString(status);
    status = MH_CreateHook(target, detour, &trampoline);
    if (status != MH_OK) {
        error = MH_StatusToString(status);
        goto fail;
    }
    if (!copy_memory(address, recheck, sizeof(recheck)) ||
        memcmp(info->before, recheck, sizeof(recheck)) != 0) {
        error = "UiCommandLoop entry changed while preparing the hook";
        goto fail;
    }
    InterlockedExchangePointer(original, trampoline);
    status = MH_EnableHook(target);
    if (status != MH_OK) {
        error = MH_StatusToString(status);
        goto fail;
    }
    if (!copy_memory(address, info->after, sizeof(info->after)))
        memset(info->after, 0, sizeof(info->after));
    return NULL;

fail:
    InterlockedExchangePointer(original, NULL);
    MH_Uninitialize();
    return error;
}
