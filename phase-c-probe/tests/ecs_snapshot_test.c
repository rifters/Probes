#include "../src/ecs_snapshot.h"

#include <assert.h>
#include <string.h>

static unsigned char memory[0x4000];
static uintptr_t unreadable_address;

static int read_fake(uintptr_t address, void* output, size_t length) {
    if (address == unreadable_address) return 0;
    if (address < 0x1000 || address - 0x1000 > sizeof(memory) ||
        length > sizeof(memory) - (address - 0x1000))
        return 0;
    memcpy(output, memory + (address - 0x1000), length);
    return 1;
}
static void put64(uintptr_t address, uint64_t value) { memcpy(memory + (address - 0x1000), &value, 8); }
static void put32(uintptr_t address, uint32_t value) { memcpy(memory + (address - 0x1000), &value, 4); }

static const struct EcsEntity* find(const struct EcsSnapshot* snapshot, uint32_t id) {
    size_t i;
    for (i = 0; i < snapshot->entity_count; ++i)
        if (snapshot->entities[i].id == id) return &snapshot->entities[i];
    return NULL;
}

int main(void) {
    /* registry 0x1000; used 0x1400; ids 0x1500; records 0x1600; record i at
       0x2000 + 0x40*i; archetypes at 0x3000 (types 5, 77) and 0x3100 (type 42) */
    const uintptr_t registry = 0x1000;
    struct EcsSnapshot snapshot;
    const struct EcsEntity* entity;
    static const uint32_t ids[] = {1, 0, 1029, 3001, 0, 3002, 70000, 9};
    static const uintptr_t archetypes[] = {0x3000, 0, 0x3000, 0x3100, 0, 0x3100, 0x3800, 0x3000};
    unsigned i;

    put64(registry + 0x150, 0x1400);
    put64(registry + 0x158, 8);
    put64(registry + 0x170, 0x1500);
    put64(registry + 0x188, 0x1600);
    put64(0x1400, 0xed); /* slots 0,2,3,5,6,7 */
    for (i = 0; i < 8; ++i) {
        put32(0x1500 + 4 * i, ids[i]);
        put64(0x1600 + 8 * i, 0x2000 + 0x40 * i);
        put64(0x2000 + 0x40 * i + 0x18, archetypes[i]);
    }
    put64(0x3000, UINT64_C(1) << 5);
    put64(0x3008, UINT64_C(1) << (77 - 64));
    put64(0x3100, UINT64_C(1) << 42);
    unreadable_address = 0x3800; /* entity 70000's archetype cannot be read */

    assert(!EcsSnapshotRead(read_fake, registry, &snapshot));
    assert(snapshot.capacity == 8 && snapshot.entity_count == 6);
    assert(snapshot.player_count == 2 && snapshot.archetype_count == 2);
    assert(snapshot.unreadable == 1);
    entity = find(&snapshot, 1029);
    assert(entity && entity->record == 0x2000 + 0x40 * 2);
    assert(EcsHasType(&snapshot, entity, 5) && EcsHasType(&snapshot, entity, 77));
    assert(!EcsHasType(&snapshot, entity, 42) && !EcsHasType(&snapshot, entity, 640));
    entity = find(&snapshot, 3002);
    assert(entity && EcsHasType(&snapshot, entity, 42) && !EcsHasType(&snapshot, entity, 5));
    entity = find(&snapshot, 70000);
    assert(entity && entity->archetype == ECS_NO_ARCHETYPE && !EcsHasType(&snapshot, entity, 5));
    assert(!find(&snapshot, 4));
    EcsSnapshotFree(&snapshot);

    put64(registry + 0x158, 0); /* an empty table is not an error */
    assert(!EcsSnapshotRead(read_fake, registry, &snapshot) && snapshot.entity_count == 0);
    EcsSnapshotFree(&snapshot);

    put64(registry + 0x158, (uint64_t)ECS_MAX_CAPACITY + 1);
    assert(EcsSnapshotRead(read_fake, registry, &snapshot) != NULL);
    put64(registry + 0x158, 8);
    put64(registry + 0x170, 0);
    assert(strstr(EcsSnapshotRead(read_fake, registry, &snapshot), "0x170"));
    assert(!snapshot.entities && snapshot.entity_count == 0);
    assert(EcsSnapshotRead(read_fake, 0, &snapshot) != NULL);
    return 0;
}
