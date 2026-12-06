#ifndef PHASE_C_ENTRY_GUARD_H
#define PHASE_C_ENTRY_GUARD_H

#include <stddef.h>
#include <stdint.h>

#define UI_ENTRY_SNAPSHOT_SIZE 16

enum UiEntryKind {
    UI_ENTRY_UNKNOWN,
    UI_ENTRY_ORIGINAL,
    UI_ENTRY_REL32_JUMP,       /* E9 rel32 */
    UI_ENTRY_MOV_RAX_JUMP,     /* 48 B8 imm64; FF E0 */
    UI_ENTRY_RIP_INDIRECT_JUMP /* FF 25 00000000; imm64 */
};

/* Classifies the first bytes of UiCommandLoop (build 1317040). For a jump
   left by another mod's hook, *destination receives where it leads. */
enum UiEntryKind DecodeUiEntry(const unsigned char* bytes, size_t length,
                               uintptr_t address, uintptr_t* destination);
const char* UiEntryKindName(enum UiEntryKind kind);

#endif
