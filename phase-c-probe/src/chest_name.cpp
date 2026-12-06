#include "chest_name.h"

#include <cstring>

namespace nameprobe {

ChestNameResult FindChestNameCandidate(
    ReadMemory read, void* context, std::uint64_t store,
    const ComponentCandidate* candidates, std::size_t count,
    char* output, std::size_t output_size, std::size_t* text_size,
    std::uint16_t* component_type) {
    if (output && output_size) output[0] = '\0';
    if (text_size) *text_size = 0;
    if (component_type) *component_type = 0;
    if (!read || !store || (!candidates && count) || count > 640 ||
        !output || !output_size || !text_size || !component_type)
        return ChestNameResult::invalid_argument;

    char resolved[4097];
    char selected[4097];
    bool found = false;
    std::size_t selected_size = 0;
    std::uint16_t selected_type = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!candidates[i].value) continue;

        std::size_t length = 0;
        const auto result = ResolveString(read, context, store, candidates[i].value,
                                          resolved, sizeof(resolved), &length);
        if (result == ResolveResult::not_found) continue;
        if (result == ResolveResult::text_too_long)
            return ChestNameResult::text_too_long;
        if (result != ResolveResult::found)
            return ChestNameResult::store_error;
        if (found) return ChestNameResult::ambiguous;
        if (length >= output_size) return ChestNameResult::text_too_long;
        std::memcpy(selected, resolved, length + 1);
        selected_size = length;
        selected_type = candidates[i].type;
        found = true;
    }

    if (!found) return ChestNameResult::not_found;
    std::memcpy(output, selected, selected_size + 1);
    *text_size = selected_size;
    *component_type = selected_type;
    return ChestNameResult::found_candidate;
}

} // namespace nameprobe
