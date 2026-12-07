#include "inventory_layout.h"

#include <string.h>

int InvParseLinks(const unsigned char* data, size_t size, struct InvLinks* links) {
    unsigned i;
    int kept = 0;
    memset(links, 0, sizeof(*links));
    if (!data || size < INV_SETUP_SIZE) return -1;
    memcpy(links->entity, data, sizeof(links->entity));
    memcpy(links->kind, data + 0x40, sizeof(links->kind));
    for (i = 0; i < INV_LINKS; ++i) {
        if (links->entity[i] && links->entity[i] != UINT32_MAX &&
            links->kind[i] >= 1 && links->kind[i] <= 5) {
            ++kept;
        } else {
            links->entity[i] = 0;
            links->kind[i] = 0;
        }
    }
    return kept;
}

int InvSlotUsed(const unsigned char* slot, size_t slot_size) {
    size_t i;
    for (i = 0; i < slot_size; ++i)
        if (slot[i]) return 1;
    return 0;
}

static uint32_t read_le(const unsigned char* bytes, unsigned width) {
    uint32_t value = 0;
    unsigned i;
    for (i = 0; i < width; ++i) value |= (uint32_t)bytes[i] << (8 * i);
    return value;
}

size_t InvFindValuePair(const unsigned char* a, const unsigned char* b,
                        size_t slot_size, uint32_t value_a, uint32_t value_b,
                        struct InvValueMatch* matches, size_t capacity) {
    static const unsigned widths[] = {4, 2, 1};
    size_t found = 0, offset;
    unsigned w;
    for (offset = 0; offset < slot_size; ++offset) {
        for (w = 0; w < 3; ++w) {
            const unsigned width = widths[w];
            if (offset % width != 0 || offset + width > slot_size) continue;
            if (read_le(a + offset, width) != value_a ||
                read_le(b + offset, width) != value_b)
                continue;
            if (found < capacity) {
                matches[found].offset = (uint8_t)offset;
                matches[found].width = (uint8_t)width;
                ++found;
            }
            break;
        }
    }
    return found;
}
