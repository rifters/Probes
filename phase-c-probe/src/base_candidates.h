#pragma once

#include "string_store.h"

namespace nameprobe {

enum class BaseCandidatesResult {
    found,
    no_base,
    invalid_argument,
    invalid_layout,
    unreadable,
    too_many
};

// The entity buffer is valid only on found. Entries are candidate containers,
// not verified storage chests.
BaseCandidatesResult ReadBaseCandidates(
    ReadMemory read, void* context, std::uint64_t client,
    std::uint32_t* player_id, std::uint32_t* entities,
    std::size_t entity_capacity, std::size_t* entity_count);

} // namespace nameprobe
