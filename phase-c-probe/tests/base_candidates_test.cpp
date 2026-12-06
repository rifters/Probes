#include "../src/base_candidates.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
struct Memory {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x500000);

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

constexpr std::uint64_t kClient = 0x1000;
constexpr std::uint64_t kWorld = 0x10000;
constexpr std::uint64_t kRegistry = 0x20000;
constexpr std::uint64_t kBase = kRegistry + 0x30;

Memory fixture() {
    Memory mem;
    mem.put<std::uint64_t>(kClient + 0x47d4e0, kWorld);
    mem.put<std::uint32_t>(kClient + 0x466b44, 5);
    mem.put<std::uint64_t>(kWorld + 0x3ec8, kRegistry);
    mem.put<std::uint64_t>(kRegistry + 0x10, kWorld + 0x2c68);
    mem.put<std::uint32_t>(kRegistry + 0x24, 1);
    for (std::size_t i = 0; i < 3; ++i) {
        mem.put<std::int64_t>(kWorld + 0x2c18 + i * 8, 0);
        mem.put<float>(kBase + 0xf0 + i * 4, -10.0f);
        mem.put<float>(kBase + 0x100 + i * 4, 10.0f);
    }
    mem.put<std::uint64_t>(kBase, 0x30000);
    mem.put<std::uint64_t>(kBase + 8, 2);
    mem.put<std::uint32_t>(0x30000, 1032);
    mem.put<std::uint32_t>(0x30004, 1035);
    return mem;
}
} // namespace

int main() {
    using nameprobe::BaseCandidatesResult;
    auto mem = fixture();
    std::uint32_t player = 0;
    std::uint32_t entities[4] = {};
    std::size_t count = 0;
    auto read = [&]() {
        return nameprobe::ReadBaseCandidates(read_memory, &mem, kClient, &player,
                                             entities, 4, &count);
    };
    assert(read() == BaseCandidatesResult::found);
    assert(player == 6 && count == 2 && entities[0] == 1032 && entities[1] == 1035);

    mem.put<std::int64_t>(kWorld + 0x2c18, 10LL * 4294967296LL);
    assert(read() == BaseCandidatesResult::no_base);
    assert(player == 0 && count == 0);

    mem = fixture();
    mem.put<std::uint64_t>(kRegistry + 0x10, kWorld);
    assert(read() == BaseCandidatesResult::invalid_layout);

    mem = fixture();
    mem.put<std::uint32_t>(kRegistry + 0x24, 1025);
    assert(read() == BaseCandidatesResult::invalid_layout);

    mem = fixture();
    mem.put<std::uint64_t>(kBase + 8, 5);
    assert(read() == BaseCandidatesResult::too_many);
    assert(player == 0 && count == 0);

    mem = fixture();
    mem.put<std::uint64_t>(kBase, mem.bytes.size() - 2);
    assert(read() == BaseCandidatesResult::unreadable);
    assert(player == 0 && count == 0);

    mem = fixture();
    mem.put<float>(kBase + 0xf0, 10.0f);
    assert(read() == BaseCandidatesResult::invalid_layout);
}
