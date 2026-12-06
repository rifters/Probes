#include "../src/probe_snapshot.h"

#include <cassert>
#include <cstring>
#include <vector>

namespace {
struct Fake {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x500000);
    bool record_error = false;

    template <typename T>
    void put(std::size_t offset, T value) {
        assert(offset + sizeof(value) <= bytes.size());
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }
};

bool read_memory(void* context, std::uint64_t address, void* output, std::size_t size) {
    auto& bytes = static_cast<Fake*>(context)->bytes;
    if (address > bytes.size() || size > bytes.size() - address) return false;
    std::memcpy(output, bytes.data() + address, size);
    return true;
}

bool get_record(void* context, std::uint32_t entity, std::uint64_t* address) {
    if (static_cast<Fake*>(context)->record_error) return false;
    *address = entity == 1032 ? 0x40000 : 0;
    return true;
}

bool get_component(void*, std::uint32_t entity, std::uint16_t type,
                   std::uint64_t* address) {
    assert(entity == 1032);
    *address = type == 11 ? 0x42000 : 0;
    return true;
}

Fake fixture() {
    Fake fake;
    fake.put<std::uint64_t>(0x1000 + 0x47d4e0, 0x10000);
    fake.put<std::uint32_t>(0x1000 + 0x466b44, 5);
    fake.put<std::uint64_t>(0x1000 + 0xf0, 0x50000);
    fake.put<std::uint64_t>(0x10000 + 0x3ec8, 0x20000);
    fake.put<std::uint64_t>(0x20000 + 0x10, 0x10000 + 0x2c68);
    fake.put<std::uint32_t>(0x20000 + 0x24, 1);
    for (std::size_t i = 0; i < 3; ++i) {
        fake.put<float>(0x20030 + 0xf0 + i * 4, -10.0f);
        fake.put<float>(0x20030 + 0x100 + i * 4, 10.0f);
    }
    fake.put<std::uint64_t>(0x20030, 0x30000);
    fake.put<std::uint64_t>(0x20030 + 8, 2);
    fake.put<std::uint32_t>(0x30000, 1032);
    fake.put<std::uint32_t>(0x30004, 1035);
    fake.put<std::uint64_t>(0x40000 + 0x18, 0x41000);
    fake.put<std::uint64_t>(0x41000, std::uint64_t{1} << 11);
    fake.put<std::uint64_t>(0x42000, 42);
    fake.put<std::uint64_t>(0x50000 + 0x198, 0x51000);
    fake.put<std::uint64_t>(0x50000 + 0x1a0, 1);
    fake.put<std::uint64_t>(0x50000 + 0x1b8, 0x52000);
    fake.put<std::uint64_t>(0x50000 + 0x1d0, 0x53000);
    fake.put<std::uint64_t>(0x51000, 1);
    fake.put<std::uint64_t>(0x52000, 42);
    fake.put<std::uint64_t>(0x53000, 0x54000);
    fake.put<std::uint64_t>(0x54000 + 0x18, 0x55000);
    fake.put<std::uint64_t>(0x54000 + 0x20, 5);
    std::memcpy(fake.bytes.data() + 0x55000, "Stone", 5);
    return fake;
}
} // namespace

int main() {
    using namespace nameprobe;
    auto fake = fixture();
    Observation observations[2]{};
    std::size_t count = 0;
    std::uint32_t player = 0, failed = 0;
    auto snapshot = [&](std::size_t capacity) {
        return ProbeSnapshot(read_memory, get_record, get_component, &fake, 0x1000,
                             observations, capacity, &count, &player, &failed);
    };
    assert(snapshot(2) == SnapshotResult::found);
    assert(player == 6 && count == 2 && failed == 0);
    assert(observations[0].entity == 1032);
    assert(observations[0].status == ObservationStatus::name_candidate);
    assert(observations[0].component_type == 11 && observations[0].string_id == 42);
    assert(std::strcmp(observations[0].name, "Stone") == 0);
    assert(observations[1].status == ObservationStatus::no_entity_record);

    assert(snapshot(1) == SnapshotResult::too_many && count == 0 && player == 0);
    fake.record_error = true;
    assert(snapshot(2) == SnapshotResult::entity_error && failed == 1032 && count == 0);
}
