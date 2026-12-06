#pragma once

#include "string_store.h"

namespace nameprobe {

struct ComponentCandidate {
    std::uint16_t type;
    std::uint64_t value;
};

enum class ChestNameResult {
    found_candidate,
    not_found,
    ambiguous,
    invalid_argument,
    store_error,
    text_too_long
};

// A matching component is only a candidate, not proof of its ECS type.
ChestNameResult FindChestNameCandidate(
    ReadMemory read, void* context, std::uint64_t store,
    const ComponentCandidate* candidates, std::size_t count,
    char* output, std::size_t output_size, std::size_t* text_size,
    std::uint16_t* component_type);

} // namespace nameprobe
