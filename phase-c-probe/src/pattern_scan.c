#include "pattern_scan.h"

struct PatternMatches FindPattern(const unsigned char* data, size_t data_size,
                                  const unsigned char* pattern, const char* mask,
                                  size_t pattern_size) {
    struct PatternMatches result = {0, 0};
    size_t offset;
    if (!data || !pattern || !mask || !pattern_size || pattern_size > data_size)
        return result;
    for (offset = 0; offset <= data_size - pattern_size; ++offset) {
        size_t i;
        for (i = 0; i < pattern_size; ++i) {
            if (mask[i] == 'x' && data[offset + i] != pattern[i]) break;
        }
        if (i == pattern_size) {
            if (!result.count) result.first_offset = offset;
            ++result.count;
        }
    }
    return result;
}
