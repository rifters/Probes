#pragma once

#include <cstddef>
#include <cstdint>

namespace nameprobe {

using ReadMemory = bool (*)(void* context, std::uint64_t address, void* output,
                            std::size_t size);

enum class ResolveResult {
    found,
    not_found,
    invalid_argument,
    invalid_store,
    unreadable,
    text_too_long
};

// Reads one known string ID; no output is valid unless the result is found.
ResolveResult ResolveString(ReadMemory read, void* context, std::uint64_t store,
                            std::uint64_t id, char* output,
                            std::size_t output_size, std::size_t* text_size);

} // namespace nameprobe
