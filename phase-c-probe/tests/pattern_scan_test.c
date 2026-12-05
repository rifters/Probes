#include "../src/pattern_scan.h"

#include <assert.h>

int main(void) {
    const unsigned char data[] = {1, 2, 3, 1, 9, 3};
    const unsigned char pattern[] = {1, 2, 3};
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
    return 0;
}
