#include "../src/entry_guard.h"

#include <assert.h>
#include <string.h>

int main(void) {
    const uintptr_t address = UINT64_C(0x140856b60);
    const uint64_t absolute = UINT64_C(0x00007ff812345678);
    unsigned char entry[UI_ENTRY_SNAPSHOT_SIZE] = {
        0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41,
        0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c
    };
    uintptr_t destination = 1;
    int32_t displacement = -0x886b65; /* lands 0x30000 below the image base */

    assert(DecodeUiEntry(entry, sizeof(entry), address, &destination) ==
           UI_ENTRY_ORIGINAL && destination == 0);
    entry[6] ^= 1;
    assert(DecodeUiEntry(entry, sizeof(entry), address, &destination) ==
           UI_ENTRY_UNKNOWN);

    memset(entry, 0x90, sizeof(entry));
    entry[0] = 0xe9;
    memcpy(entry + 1, &displacement, sizeof(displacement));
    assert(DecodeUiEntry(entry, sizeof(entry), address, &destination) ==
           UI_ENTRY_REL32_JUMP && destination == UINT64_C(0x13ffd0000));

    memset(entry, 0x90, sizeof(entry));
    entry[0] = 0x48; entry[1] = 0xb8; entry[10] = 0xff; entry[11] = 0xe0;
    memcpy(entry + 2, &absolute, sizeof(absolute));
    assert(DecodeUiEntry(entry, sizeof(entry), address, &destination) ==
           UI_ENTRY_MOV_RAX_JUMP && destination == absolute);
    entry[11] = 0xe1; /* jmp rcx is not the recognized form */
    assert(DecodeUiEntry(entry, sizeof(entry), address, &destination) ==
           UI_ENTRY_UNKNOWN && destination == 0);

    memset(entry, 0, sizeof(entry));
    entry[0] = 0xff; entry[1] = 0x25;
    memcpy(entry + 6, &absolute, sizeof(absolute));
    assert(DecodeUiEntry(entry, sizeof(entry), address, &destination) ==
           UI_ENTRY_RIP_INDIRECT_JUMP && destination == absolute);
    entry[2] = 8; /* slot elsewhere: not decoded */
    assert(DecodeUiEntry(entry, sizeof(entry), address, &destination) ==
           UI_ENTRY_UNKNOWN);

    assert(DecodeUiEntry(NULL, sizeof(entry), address, &destination) ==
           UI_ENTRY_UNKNOWN);
    assert(DecodeUiEntry(entry, 13, address, &destination) == UI_ENTRY_UNKNOWN);
    return 0;
}
