#include "../src/string_store.h"
#include "../src/chest_name.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
struct Memory {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x2000);

    template <typename T>
    void put(std::size_t address, T value) {
        assert(address + sizeof(value) <= bytes.size());
        std::memcpy(bytes.data() + address, &value, sizeof(value));
    }
};

bool read_memory(void* context, std::uint64_t address, void* output, std::size_t size) {
    const auto& bytes = static_cast<Memory*>(context)->bytes;
    if (address > bytes.size() || size > bytes.size() - address) return false;
    std::memcpy(output, bytes.data() + address, size);
    return true;
}

Memory fixture() {
    Memory mem;
    mem.put<std::uint64_t>(0x100 + 0x198, 0x500);
    mem.put<std::uint64_t>(0x100 + 0x1a0, 65);
    mem.put<std::uint64_t>(0x100 + 0x1b8, 0x600);
    mem.put<std::uint64_t>(0x100 + 0x1d0, 0x900);
    mem.put<std::uint64_t>(0x508, 1);
    mem.put<std::uint64_t>(0x600 + 64 * 8, 42);
    mem.put<std::uint64_t>(0x900 + 64 * 8, 0xc00);
    mem.put<std::uint64_t>(0xc00 + 0x18, 0xe00);
    mem.put<std::uint64_t>(0xc00 + 0x20, 5);
    std::memcpy(mem.bytes.data() + 0xe00, "Stone", 5);
    return mem;
}
} // namespace

int main() {
    using nameprobe::ResolveResult;
    auto mem = fixture();
    char text[32] = {};
    std::size_t length = 99;
    assert(nameprobe::ResolveString(read_memory, &mem, 0x100, 42, text,
                                    sizeof(text), &length) == ResolveResult::found);
    assert(length == 5 && std::strcmp(text, "Stone") == 0);

    assert(nameprobe::ResolveString(read_memory, &mem, 0x100, 43, text,
                                    sizeof(text), &length) == ResolveResult::not_found);
    assert(length == 0 && text[0] == '\0');

    mem.put<std::uint64_t>(0x100 + 0x1a0, 0x10001);
    assert(nameprobe::ResolveString(read_memory, &mem, 0x100, 42, text,
                                    sizeof(text), &length) == ResolveResult::invalid_store);

    mem = fixture();
    mem.put<std::uint64_t>(0xc00 + 0x20, 4097);
    assert(nameprobe::ResolveString(read_memory, &mem, 0x100, 42, text,
                                    sizeof(text), &length) == ResolveResult::text_too_long);
    mem.put<std::uint64_t>(0xc00 + 0x20, 5);
    assert(nameprobe::ResolveString(read_memory, &mem, 0x100, 42, text, 5,
                                    &length) == ResolveResult::text_too_long);

    mem.put<std::uint64_t>(0xc00 + 0x18, 0x1fff);
    assert(nameprobe::ResolveString(read_memory, &mem, 0x100, 42, text,
                                    sizeof(text), &length) == ResolveResult::unreadable);
    assert(length == 0 && text[0] == '\0');
    assert(nameprobe::ResolveString(read_memory, &mem, UINT64_MAX - 100, 42, text,
                                    sizeof(text), &length) == ResolveResult::unreadable);

    using nameprobe::ChestNameResult;
    mem = fixture();
    nameprobe::ComponentCandidate candidates[] = {{3, 0}, {9, 42}, {11, 99}};
    std::uint16_t type = 0;
    assert(nameprobe::FindChestNameCandidate(read_memory, &mem, 0x100, candidates, 3,
                                            text, sizeof(text), &length, &type) ==
           ChestNameResult::found_candidate);
    assert(length == 5 && type == 9 && std::strcmp(text, "Stone") == 0);

    candidates[2].value = 42;
    assert(nameprobe::FindChestNameCandidate(read_memory, &mem, 0x100, candidates, 3,
                                            text, sizeof(text), &length, &type) ==
           ChestNameResult::ambiguous);
    assert(text[0] == '\0' && length == 0 && type == 0);

    candidates[1].value = 0;
    candidates[2].value = 99;
    assert(nameprobe::FindChestNameCandidate(read_memory, &mem, 0x100, candidates, 3,
                                            text, sizeof(text), &length, &type) ==
           ChestNameResult::not_found);

    candidates[1].value = 42;
    assert(nameprobe::FindChestNameCandidate(read_memory, &mem, 0x100, candidates, 3,
                                            text, 5, &length, &type) ==
           ChestNameResult::text_too_long);
    assert(text[0] == '\0' && length == 0 && type == 0);

    mem.put<std::uint64_t>(0x500, 1);
    mem.put<std::uint64_t>(0x600, 77);
    candidates[2].value = 77;
    assert(nameprobe::FindChestNameCandidate(read_memory, &mem, 0x100, candidates, 3,
                                            text, sizeof(text), &length, &type) ==
           ChestNameResult::store_error);
    assert(text[0] == '\0' && length == 0 && type == 0);

    mem.put<std::uint64_t>(0x100 + 0x1a0, 0x10001);
    assert(nameprobe::FindChestNameCandidate(read_memory, &mem, 0x100, candidates, 3,
                                            text, sizeof(text), &length, &type) ==
           ChestNameResult::store_error);
    assert(nameprobe::FindChestNameCandidate(read_memory, &mem, 0x100, candidates, 641,
                                            text, sizeof(text), &length, &type) ==
           ChestNameResult::invalid_argument);
}
