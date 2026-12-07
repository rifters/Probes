#include "../src/inventory_layout.h"

#include <assert.h>
#include <string.h>

int main(void) {
    unsigned char setup[96];
    unsigned char logs[12] = {0xd5,0xf1,0x0c,0x2b, 7,0,0,0, 0,0,0,0};
    unsigned char stone[12] = {0x44,0x33,0x22,0x11, 3,0,0,0, 0,0,0,0};
    unsigned char empty[12] = {0};
    struct InvLinks links;
    struct InvValueMatch matches[4];
    const uint32_t ids[3] = {1029, 3001, 3002};

    memset(setup, 0, sizeof(setup));
    memcpy(setup, ids, sizeof(ids));
    setup[0x40] = 4; setup[0x41] = 4; setup[0x42] = 3;
    assert(InvParseLinks(setup, sizeof(setup), &links) == 3);
    assert(links.entity[1] == 3001 && links.kind[2] == 3 && links.entity[3] == 0);
    setup[0x42] = 6; /* an entry with an invalid category is dropped */
    assert(InvParseLinks(setup, sizeof(setup), &links) == 2);
    assert(links.entity[2] == 0 && links.kind[2] == 0 && links.entity[1] == 3001);
    memset(setup, 0xff, 64); /* unused entries stored as 0xffffffff */
    memcpy(setup, ids, 4);
    memset(setup + 0x40, 4, 16);
    assert(InvParseLinks(setup, sizeof(setup), &links) == 1 && links.entity[0] == 1029);
    memset(setup, 0, sizeof(setup));
    setup[0x46] = 4; /* a category without an entity is ignored */
    assert(InvParseLinks(setup, sizeof(setup), &links) == 0);
    assert(InvParseLinks(setup, INV_SETUP_SIZE - 1, &links) == -1);

    assert(InvSlotUsed(logs, 12) && !InvSlotUsed(empty, 12));

    assert(InvFindValuePair(logs, stone, 12, 7, 3, matches, 4) == 1);
    assert(matches[0].offset == 4 && matches[0].width == 4);
    assert(InvFindValuePair(stone, logs, 12, 7, 3, matches, 4) == 0);
    logs[5] = 1; /* count is then 263 as u32 and u16, but 7 as a single byte */
    assert(InvFindValuePair(logs, stone, 12, 7, 3, matches, 4) == 1);
    assert(matches[0].offset == 4 && matches[0].width == 1);
    logs[5] = 0;
    logs[8] = 7; stone[8] = 3; /* a second field that also holds 7 and 3 */
    assert(InvFindValuePair(logs, stone, 12, 7, 3, matches, 4) == 2);
    assert(matches[1].offset == 8);
    assert(InvFindValuePair(logs, stone, 12, 7, 3, matches, 1) == 1);
    return 0;
}
