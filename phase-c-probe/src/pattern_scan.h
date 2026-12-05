#pragma once

#include <stddef.h>

struct PatternMatches {
    size_t count;
    size_t first_offset;
};

struct PatternMatches FindPattern(const unsigned char* data, size_t data_size,
                                  const unsigned char* pattern, const char* mask,
                                  size_t pattern_size);
