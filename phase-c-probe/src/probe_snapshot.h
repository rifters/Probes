#pragma once

#include "base_candidates.h"
#include "ecs_candidates.h"

namespace nameprobe {

using GetEntityRecord = bool (*)(void* context, std::uint32_t entity,
                                 std::uint64_t* address);

enum class ObservationStatus {
    name_candidate,
    no_name_candidate,
    ambiguous,
    text_too_long,
    no_entity_record
};

struct Observation {
    std::uint32_t entity;
    ObservationStatus status;
    std::uint16_t component_type;
    std::uint64_t string_id;
    char name[256];
};

enum class SnapshotResult {
    found,
    invalid_argument,
    no_base,
    base_error,
    too_many,
    store_error,
    entity_error
};

// Called only while the adapter guarantees a stable client/registry and game
// thread. Outputs are valid only on found, except failed_entity on entity_error.
SnapshotResult ProbeSnapshot(
    ReadMemory read, GetEntityRecord get_record, GetComponentAddress get_component,
    void* context, std::uint64_t client, Observation* observations,
    std::size_t capacity, std::size_t* observation_count, std::uint32_t* player_id,
    std::uint32_t* failed_entity);

} // namespace nameprobe
