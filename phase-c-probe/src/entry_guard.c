#include "entry_guard.h"

#include <string.h>

enum UiEntryKind DecodeUiEntry(const unsigned char* bytes, size_t length,
                               uintptr_t address, uintptr_t* destination) {
    static const unsigned char original[] = {
        0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54,
        0x41, 0x55, 0x41, 0x56, 0x41, 0x57
    };
    static const unsigned char zero_displacement[4] = {0, 0, 0, 0};
    if (destination) *destination = 0;
    if (!bytes || !destination || length < UI_ENTRY_SNAPSHOT_SIZE)
        return UI_ENTRY_UNKNOWN;
    if (memcmp(bytes, original, sizeof(original)) == 0)
        return UI_ENTRY_ORIGINAL;
    if (bytes[0] == 0xe9) {
        int32_t displacement;
        memcpy(&displacement, bytes + 1, sizeof(displacement));
        *destination = address + 5 + (uintptr_t)(intptr_t)displacement;
        return UI_ENTRY_REL32_JUMP;
    }
    if (bytes[0] == 0x48 && bytes[1] == 0xb8 &&
        bytes[10] == 0xff && bytes[11] == 0xe0) {
        uint64_t absolute;
        memcpy(&absolute, bytes + 2, sizeof(absolute));
        *destination = (uintptr_t)absolute;
        return UI_ENTRY_MOV_RAX_JUMP;
    }
    if (bytes[0] == 0xff && bytes[1] == 0x25 &&
        memcmp(bytes + 2, zero_displacement, sizeof(zero_displacement)) == 0) {
        uint64_t absolute;
        memcpy(&absolute, bytes + 6, sizeof(absolute));
        *destination = (uintptr_t)absolute;
        return UI_ENTRY_RIP_INDIRECT_JUMP;
    }
    return UI_ENTRY_UNKNOWN;
}

const char* UiEntryKindName(enum UiEntryKind kind) {
    switch (kind) {
    case UI_ENTRY_ORIGINAL: return "original prologue";
    case UI_ENTRY_REL32_JUMP: return "existing hook (E9 rel32 jump)";
    case UI_ENTRY_MOV_RAX_JUMP: return "existing hook (mov rax, imm64; jmp rax)";
    case UI_ENTRY_RIP_INDIRECT_JUMP: return "existing hook (jmp [rip+0])";
    default: return "unknown bytes";
    }
}
