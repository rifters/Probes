#include "../src/pattern_scan.h"

#include <assert.h>

int main(void) {
    const unsigned char data[] = {1, 2, 3, 1, 9, 3};
    const unsigned char pattern[] = {1, 2, 3};
    const unsigned char relocated_ui_loop[] = {
        0x48,0x81,0xec,0xa8,0x00,0x00,0x00,
        0x48,0x8d,0x81,0xb8,0x55,0x03,0x00
    };
    const unsigned char ui_text[] = {
        0xcc,0xcc,0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,
        0x41,0x56,0x41,0x57,0x48,0x8d,0x6c,0x24,0xe1,
        0x48,0x81,0xec,0xa8,0x00,0x00,0x00,
        0x48,0x8d,0x81,0xb8,0x55,0x03,0x00
    };
    struct PatternMatches result = FindPattern(data, sizeof(data), pattern, "xxx", 3);
    assert(result.count == 1 && result.first_offset == 0);
    result = FindPattern(data, sizeof(data), pattern, "x?x", 3);
    assert(result.count == 2 && result.first_offset == 0);
    result = FindPattern(data, sizeof(data), pattern, "xxx", 0);
    assert(result.count == 0);
    result = FindPattern(data, 2, pattern, "xxx", 3);
    assert(result.count == 0);
    result = FindPattern(data + 1, 2, pattern, "xx", 2);
    assert(result.count == 0);
    result = FindPattern(ui_text, sizeof(ui_text), relocated_ui_loop,
                         "xxxxxxxxxxxxxx", sizeof(relocated_ui_loop));
    assert(result.count == 1 && result.first_offset == 20);
    assert((long)result.first_offset - 18 == 2);
    return 0;
}
