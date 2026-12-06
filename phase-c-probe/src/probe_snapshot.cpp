#include "probe_snapshot.h"

#include <limits>

namespace nameprobe {

SnapshotResult ProbeSnapshot(
    ReadMemory read, GetEntityRecord get_record, GetComponentAddress get_component,
    void* context, std::uint64_t client, Observation* observations,
    std::size_t capacity, std::size_t* observation_count, std::uint32_t* player_id,
    std::uint32_t* failed_entity) {
    if (observation_count) *observation_count = 0;
    if (player_id) *player_id = 0;
    if (failed_entity) *failed_entity = 0;
    if (!read || !get_record || !get_component || !client ||
        (!observations && capacity) || !observation_count || !player_id || !failed_entity)
        return SnapshotResult::invalid_argument;

    std::uint32_t entities[256];
    std::uint32_t found_player = 0;
    std::size_t entity_count = 0;
    const auto base_result = ReadBaseCandidates(read, context, client, &found_player,
                                                 entities, 256, &entity_count);
    if (base_result == BaseCandidatesResult::no_base) return SnapshotResult::no_base;
    if (base_result == BaseCandidatesResult::too_many || entity_count > capacity)
        return SnapshotResult::too_many;
    if (base_result != BaseCandidatesResult::found) return SnapshotResult::base_error;

    std::uint64_t store;
    if (client > std::numeric_limits<std::uint64_t>::max() - 0xf7 ||
        !read(context, client + 0xf0, &store, sizeof(store)) || !store)
        return SnapshotResult::store_error;

    std::size_t written = 0;
    for (std::size_t i = 0; i < entity_count; ++i) {
        if (!entities[i]) continue;
        std::uint64_t record = 0;
        if (!get_record(context, entities[i], &record)) {
            *failed_entity = entities[i];
            return SnapshotResult::entity_error;
        }
        Observation observation{};
        observation.entity = entities[i];
        if (!record) {
            observation.status = ObservationStatus::no_entity_record;
        } else {
            ComponentCandidate candidates[640];
            std::size_t candidate_count = 0;
            if (ReadEcsCandidates(read, get_component, context, record, entities[i],
                                  candidates, 640, &candidate_count) != EcsCandidatesResult::found) {
                *failed_entity = entities[i];
                return SnapshotResult::entity_error;
            }
            std::size_t text_size = 0;
            const auto result = FindChestNameCandidate(
                read, context, store, candidates, candidate_count, observation.name,
                sizeof(observation.name), &text_size, &observation.component_type);
            switch (result) {
            case ChestNameResult::found_candidate:
                observation.status = ObservationStatus::name_candidate;
                for (std::size_t j = 0; j < candidate_count; ++j) {
                    if (candidates[j].type == observation.component_type) {
                        observation.string_id = candidates[j].value;
                        break;
                    }
                }
                break;
            case ChestNameResult::not_found:
                observation.status = ObservationStatus::no_name_candidate;
                break;
            case ChestNameResult::ambiguous:
                observation.status = ObservationStatus::ambiguous;
                break;
            case ChestNameResult::text_too_long:
                observation.status = ObservationStatus::text_too_long;
                break;
            default:
                *failed_entity = entities[i];
                return SnapshotResult::store_error;
            }
        }
        observations[written++] = observation;
    }
    *observation_count = written;
    *player_id = found_player;
    return SnapshotResult::found;
}

} // namespace nameprobe
