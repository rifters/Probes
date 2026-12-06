#include "../src/ecs_candidates.h"

#include <cassert>
#include <cstdint>
#include <cstring>

namespace {
struct Fake {
    std::uint8_t memory[2048]{};
    bool fail_component = false;
};

template <typename T>
void put(Fake& fake, std::size_t offset, T value) {
    assert(offset + sizeof(value) <= sizeof(fake.memory));
    std::memcpy(fake.memory + offset, &value, sizeof(value));
}

bool read_memory(void* context, std::uint64_t address, void* output, std::size_t size) {
    auto& fake = *static_cast<Fake*>(context);
    if (address > sizeof(fake.memory) || size > sizeof(fake.memory) - address)
        return false;
    std::memcpy(output, fake.memory + address, size);
    return true;
}

bool get_component(void* context, std::uint32_t entity, std::uint16_t type,
                   std::uint64_t* address) {
    auto& fake = *static_cast<Fake*>(context);
    assert(entity == 1032);
    if (fake.fail_component) return false;
    *address = type == 4 ? 0x300 : type == 639 ? 0x308 : 0;
    return true;
}
} // namespace

int main() {
    using nameprobe::EcsCandidatesResult;
    Fake fake;
    put<std::uint64_t>(fake, 0x118, 0x200);
    put<std::uint64_t>(fake, 0x200, std::uint64_t{1} << 4);
    put<std::uint64_t>(fake, 0x248, std::uint64_t{1} << 63);
    put<std::uint64_t>(fake, 0x300, 42);
    put<std::uint64_t>(fake, 0x308, 99);
    nameprobe::ComponentCandidate candidates[2]{};
    std::size_t count = 0;
    auto result = nameprobe::ReadEcsCandidates(read_memory, get_component, &fake,
                                                0x100, 1032, candidates, 2, &count);
    assert(result == EcsCandidatesResult::found && count == 2);
    assert(candidates[0].type == 4 && candidates[0].value == 42);
    assert(candidates[1].type == 639 && candidates[1].value == 99);

    result = nameprobe::ReadEcsCandidates(read_memory, get_component, &fake,
                                           0x100, 1032, candidates, 1, &count);
    assert(result == EcsCandidatesResult::too_many && count == 0);

    fake.fail_component = true;
    result = nameprobe::ReadEcsCandidates(read_memory, get_component, &fake,
                                           0x100, 1032, candidates, 2, &count);
    assert(result == EcsCandidatesResult::component_error && count == 0);
    fake.fail_component = false;
    put<std::uint64_t>(fake, 0x118, UINT64_MAX - 70);
    result = nameprobe::ReadEcsCandidates(read_memory, get_component, &fake,
                                           0x100, 1032, candidates, 2, &count);
    assert(result == EcsCandidatesResult::unreadable && count == 0);
}
