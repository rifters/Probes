#ifndef PHASE_C_INVENTORY_LAYOUT_H
#define PHASE_C_INVENTORY_LAYOUT_H

#include <stddef.h>
#include <stdint.h>

/* Layouts from the EMF inventory docs and Quick Deposit; Phase D step 1 checks
   the slot layout live.
   InventorySetup (84 bytes): 16 u32 child inventory entities at +0, their 16
                   category bytes at +0x40 (1 Customization, 2 Equipment,
                   3 Currency, 4 Generic, 5 Virtual), isInitialized at +0x53.
   Inventory (96 bytes): 8 slots of {u32 itemId, u32 count, u32 pide}. */
#define INV_LINKS 16u
#define INV_SLOTS 8u
#define INV_SETUP_SIZE 84u
#define INV_SLOT_SIZE 12u
#define INV_PAGE_SIZE 96u

struct InvLinks {
    uint32_t entity[INV_LINKS];
    uint8_t kind[INV_LINKS];
};

/* Reads a component's first bytes as inventory links. Entries that are not a
   link (entity 0 or 0xffffffff, or a category outside 1..5) are zeroed in
   links. Returns the number of links kept, or -1 if size is too small. */
int InvParseLinks(const unsigned char* data, size_t size, struct InvLinks* links);

/* Whether any byte of the slot is non-zero. */
int InvSlotUsed(const unsigned char* slot, size_t slot_size);

struct InvValueMatch {
    uint8_t offset; /* byte offset inside the slot */
    uint8_t width;  /* 1, 2 or 4 bytes */
};

/* Offsets at which slot a holds value_a and slot b holds value_b, read as
   little-endian integers; the widest reading at each offset wins. Returns the
   number written. */
size_t InvFindValuePair(const unsigned char* a, const unsigned char* b,
                        size_t slot_size, uint32_t value_a, uint32_t value_b,
                        struct InvValueMatch* matches, size_t capacity);

#endif
