#include "string_store.h"

#include <limits>

namespace nameprobe {
namespace {

constexpr std::uint64_t kMaxCapacity = 0x10000;
constexpr std::uint64_t kMaxTextBytes = 4096;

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

ResolveResult ResolveString(ReadMemory read, void* context, std::uint64_t store,
                            std::uint64_t id, char* output,
                            std::size_t output_size, std::size_t* text_size) {
    if (text_size) *text_size = 0;
    if (output && output_size) output[0] = '\0';
    if (!read || !store || !id || !output || !output_size || !text_size)
        return ResolveResult::invalid_argument;

    std::uint64_t capacity, used, keys, entries;
    if (!read_at(read, context, store, 0x1a0, &capacity) ||
        !read_at(read, context, store, 0x198, &used) ||
        !read_at(read, context, store, 0x1b8, &keys) ||
        !read_at(read, context, store, 0x1d0, &entries))
        return ResolveResult::unreadable;
    if (capacity > kMaxCapacity) return ResolveResult::invalid_store;
    if (!capacity) return ResolveResult::not_found;
    if (!used || !keys || !entries) return ResolveResult::invalid_store;

    for (std::uint64_t i = 0; i < capacity; ++i) {
        std::uint64_t occupied;
        if (!read_at(read, context, used, (i / 64) * sizeof(occupied), &occupied))
            return ResolveResult::unreadable;
        if ((occupied & (std::uint64_t{1} << (i % 64))) == 0) continue;

        std::uint64_t key;
        if (!read_at(read, context, keys, i * sizeof(key), &key))
            return ResolveResult::unreadable;
        if (key != id) continue;

        std::uint64_t entry, text, length;
        if (!read_at(read, context, entries, i * sizeof(entry), &entry))
            return ResolveResult::unreadable;
        if (!entry) return ResolveResult::invalid_store;
        if (!read_at(read, context, entry, 0x18, &text) ||
            !read_at(read, context, entry, 0x20, &length))
            return ResolveResult::unreadable;
        if (!text || !length) return ResolveResult::invalid_store;
        if (length > kMaxTextBytes || length >= output_size)
            return ResolveResult::text_too_long;

        if (!read(context, text, output, static_cast<std::size_t>(length))) {
            output[0] = '\0';
            return ResolveResult::unreadable;
        }
        output[length] = '\0';
        *text_size = static_cast<std::size_t>(length);
        return ResolveResult::found;
    }
    return ResolveResult::not_found;
}

} // namespace nameprobe
