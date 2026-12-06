#pragma once

#include "chest_name.h"

namespace nameprobe {

// The adapter must distinguish a failed game call from an absent component.
using GetComponentAddress = bool (*)(void* context, std::uint32_t entity,
                                     std::uint16_t type, std::uint64_t* address);

enum class EcsCandidatesResult {
    found,
    invalid_argument,
    unreadable,
    component_error,
    too_many
};

// The record and registry must belong to the same live world and game thread.
// The candidate buffer is valid only on found.
EcsCandidatesResult ReadEcsCandidates(
    ReadMemory read, GetComponentAddress get_component, void* context,
    std::uint64_t entity_record, std::uint32_t entity,
    ComponentCandidate* candidates, std::size_t capacity, std::size_t* count);

} // namespace nameprobe
