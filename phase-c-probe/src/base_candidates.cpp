#include "base_candidates.h"

#include <cmath>
#include <limits>

namespace nameprobe {
namespace {

constexpr std::uint64_t kClientWorld = 0x47d4e0;
constexpr std::uint64_t kClientPlayer = 0x466b44;
constexpr std::uint64_t kWorldPlayerPosition = 0x2c18;
constexpr std::uint64_t kWorldPermissions = 0x2c68;
constexpr std::uint64_t kWorldBases = 0x3ec8;
constexpr std::uint64_t kBaseCount = 0x24;
constexpr std::uint64_t kBases = 0x30;
constexpr std::uint64_t kBaseStride = 0x130;
constexpr std::uint64_t kBaseContainerCount = 0x08;
constexpr std::uint64_t kBaseMin = 0xf0;
constexpr std::uint64_t kBaseMax = 0x100;
constexpr std::uint32_t kMaxBases = 1024;
constexpr std::uint64_t kMaxContainers = 2048;

bool add(std::uint64_t base, std::uint64_t offset, std::uint64_t* result) {
    if (offset > std::numeric_limits<std::uint64_t>::max() - base) return false;
    *result = base + offset;
    return true;
}

template <typename T>
bool read_at(ReadMemory read, void* context, std::uint64_t base,
             std::uint64_t offset, T* result) {
    std::uint64_t address;
    return add(base, offset, &address) && read(context, address, result, sizeof(T));
}

} // namespace

BaseCandidatesResult ReadBaseCandidates(
    ReadMemory read, void* context, std::uint64_t client,
    std::uint32_t* player_id, std::uint32_t* entities,
    std::size_t entity_capacity, std::size_t* entity_count) {
    if (player_id) *player_id = 0;
    if (entity_count) *entity_count = 0;
    if (!read || !client || !player_id || !entity_count ||
        (!entities && entity_capacity))
        return BaseCandidatesResult::invalid_argument;

    std::uint64_t world, registry;
    std::uint32_t handle;
    if (!read_at(read, context, client, kClientWorld, &world) ||
        !read_at(read, context, client, kClientPlayer, &handle))
        return BaseCandidatesResult::unreadable;
    if (!world || !handle) return BaseCandidatesResult::invalid_layout;
    if (!read_at(read, context, world, kWorldBases, &registry))
        return BaseCandidatesResult::unreadable;
    if (!registry) return BaseCandidatesResult::invalid_layout;

    std::uint64_t permissions, expected_permissions;
    std::uint32_t base_count;
    if (!add(world, kWorldPermissions, &expected_permissions))
        return BaseCandidatesResult::invalid_layout;
    if (!read_at(read, context, registry, 0x10, &permissions) ||
        !read_at(read, context, registry, kBaseCount, &base_count))
        return BaseCandidatesResult::unreadable;
    if (permissions != expected_permissions || base_count > kMaxBases)
        return BaseCandidatesResult::invalid_layout;

    std::int64_t fixed_position[3];
    for (std::size_t i = 0; i < 3; ++i) {
        if (!read_at(read, context, world, kWorldPlayerPosition + i * 8,
                     &fixed_position[i]))
            return BaseCandidatesResult::unreadable;
    }

    std::uint64_t selected = 0;
    for (std::uint32_t b = 0; b < base_count; ++b) {
        std::uint64_t base;
        if (!add(registry, kBases + b * kBaseStride, &base))
            return BaseCandidatesResult::invalid_layout;
        bool contains_player = true;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            float lo, hi;
            if (!read_at(read, context, base, kBaseMin + axis * 4, &lo) ||
                !read_at(read, context, base, kBaseMax + axis * 4, &hi))
                return BaseCandidatesResult::unreadable;
            if (!std::isfinite(lo) || !std::isfinite(hi) || lo >= hi)
                return BaseCandidatesResult::invalid_layout;
            const double position = static_cast<double>(fixed_position[axis]) /
                                    4294967296.0;
            if (position < lo || position >= hi) contains_player = false;
        }
        if (contains_player) {
            if (selected) return BaseCandidatesResult::invalid_layout;
            selected = base;
        }
    }
    if (!selected) return BaseCandidatesResult::no_base;

    std::uint64_t ids, count;
    if (!read_at(read, context, selected, 0, &ids) ||
        !read_at(read, context, selected, kBaseContainerCount, &count))
        return BaseCandidatesResult::unreadable;
    if (count > kMaxContainers || count > entity_capacity)
        return BaseCandidatesResult::too_many;
    if (count && !ids) return BaseCandidatesResult::invalid_layout;

    for (std::uint64_t i = 0; i < count; ++i) {
        if (!read_at(read, context, ids, i * sizeof(entities[0]), &entities[i]))
            return BaseCandidatesResult::unreadable;
    }
    *player_id = (handle & 0x3f) + 1;
    *entity_count = static_cast<std::size_t>(count);
    return BaseCandidatesResult::found;
}

} // namespace nameprobe
