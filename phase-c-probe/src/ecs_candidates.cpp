#include "ecs_candidates.h"

#include <limits>

namespace nameprobe {

EcsCandidatesResult ReadEcsCandidates(
    ReadMemory read, GetComponentAddress get_component, void* context,
    std::uint64_t entity_record, std::uint32_t entity,
    ComponentCandidate* candidates, std::size_t capacity, std::size_t* count) {
    if (count) *count = 0;
    if (!read || !get_component || !entity_record || !entity || !count ||
        (!candidates && capacity))
        return EcsCandidatesResult::invalid_argument;
    if (entity_record > std::numeric_limits<std::uint64_t>::max() - 0x1f)
        return EcsCandidatesResult::unreadable;
    std::uint64_t bits;
    if (!read(context, entity_record + 0x18, &bits, sizeof(bits)))
        return EcsCandidatesResult::unreadable;
    if (!bits || bits > std::numeric_limits<std::uint64_t>::max() - 79)
        return EcsCandidatesResult::unreadable;

    std::size_t written = 0;
    for (std::uint16_t word_index = 0; word_index < 10; ++word_index) {
        std::uint64_t word;
        if (!read(context, bits + word_index * 8, &word, sizeof(word)))
            return EcsCandidatesResult::unreadable;
        for (std::uint16_t bit = 0; bit < 64; ++bit) {
            if (!(word & (std::uint64_t{1} << bit))) continue;
            std::uint64_t address = 0;
            const auto type = static_cast<std::uint16_t>(word_index * 64 + bit);
            if (!get_component(context, entity, type, &address))
                return EcsCandidatesResult::component_error;
            if (!address) continue;
            if (written == capacity) return EcsCandidatesResult::too_many;
            std::uint64_t value;
            if (!read(context, address, &value, sizeof(value)))
                return EcsCandidatesResult::unreadable;
            candidates[written++] = {type, value};
        }
    }
    *count = written;
    return EcsCandidatesResult::found;
}

} // namespace nameprobe
