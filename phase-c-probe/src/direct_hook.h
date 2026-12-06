#ifndef PHASE_C_DIRECT_HOOK_H
#define PHASE_C_DIRECT_HOOK_H

#include <windows.h>
#include <stdint.h>

#include "entry_guard.h"

struct UiEntryHookInfo {
    enum UiEntryKind kind;
    uintptr_t existing_destination; /* where another mod's jump led, or 0 */
    unsigned char before[UI_ENTRY_SNAPSHOT_SIZE];
    unsigned char after[UI_ENTRY_SNAPSHOT_SIZE];
};

/* Hooks the function entry at target. A recognized jump left by another mod
   is kept in the chain: *original then continues through that mod. Unknown
   entry bytes are never overwritten. info is filled as far as installation
   got, also on failure. Returns NULL on success, else a static reason. */
const char* InstallUiEntryHook(void* target, void* detour,
                               PVOID volatile* original,
                               struct UiEntryHookInfo* info);

#endif
