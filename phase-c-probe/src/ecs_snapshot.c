#include "ecs_snapshot.h"

#include <stdlib.h>
#include <string.h>

#define CHUNK_SLOTS 4096u
#define ARCHETYPE_SLOTS 65536u /* power of two */
#define MAX_ARCHETYPES 32768u

static uint32_t hash_pointer(uintptr_t value) {
    return (uint32_t)(((uint64_t)value * UINT64_C(0x9e3779b97f4a7c15)) >> 40);
}

static uint32_t find_archetype(EcsRead read, struct EcsSnapshot* snapshot,
                               uint32_t* table, uintptr_t address) {
    uint32_t probe, slot = hash_pointer(address) & (ARCHETYPE_SLOTS - 1);
    struct EcsArchetype* archetype;
    unsigned word;
    for (probe = 0; probe < ARCHETYPE_SLOTS; ++probe) {
        const uint32_t entry = table[slot];
        if (!entry) break;
        if (snapshot->archetypes[entry - 1].address == address) return entry - 1;
        slot = (slot + 1) & (ARCHETYPE_SLOTS - 1);
    }
    if (snapshot->archetype_count >= MAX_ARCHETYPES) return ECS_NO_ARCHETYPE;
    archetype = &snapshot->archetypes[snapshot->archetype_count];
    if (address > UINTPTR_MAX - sizeof(archetype->bits) ||
        !read(address, archetype->bits, sizeof(archetype->bits)))
        return ECS_NO_ARCHETYPE;
    archetype->address = address;
    archetype->type_count = 0;
    for (word = 0; word < ECS_TYPE_WORDS; ++word)
        archetype->type_count += (unsigned)__builtin_popcountll(archetype->bits[word]);
    table[slot] = (uint32_t)++snapshot->archetype_count;
    return (uint32_t)(snapshot->archetype_count - 1);
}

const char* EcsSnapshotRead(EcsRead read, uintptr_t registry,
                            struct EcsSnapshot* snapshot) {
    uintptr_t used = 0, ids = 0, records = 0;
    uint64_t capacity = 0, start;
    uint64_t* used_words = NULL;
    uint32_t* id_values = NULL;
    uintptr_t* record_values = NULL;
    uint32_t* archetype_table = NULL;
    const char* error = NULL;

    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->registry = registry;
    if (!registry || registry > UINTPTR_MAX - 0x190)
        return "registry address is invalid";
    if (!read(registry + 0x158, &capacity, sizeof(capacity)))
        return "registry+0x158 entity capacity unreadable";
    snapshot->capacity = capacity;
    if (capacity > ECS_MAX_CAPACITY)
        return "registry+0x158 entity capacity is above 4194304; layout differs on this build";
    if (!capacity) return NULL;
    if (!read(registry + 0x150, &used, sizeof(used)) || !used)
        return "registry+0x150 occupancy pointer is null or unreadable";
    if (!read(registry + 0x170, &ids, sizeof(ids)) || !ids)
        return "registry+0x170 entity id pointer is null or unreadable";
    if (!read(registry + 0x188, &records, sizeof(records)) || !records)
        return "registry+0x188 entity record pointer is null or unreadable";

    snapshot->entities = (struct EcsEntity*)malloc((size_t)capacity * sizeof(*snapshot->entities));
    snapshot->archetypes = (struct EcsArchetype*)malloc(MAX_ARCHETYPES * sizeof(*snapshot->archetypes));
    archetype_table = (uint32_t*)calloc(ARCHETYPE_SLOTS, sizeof(*archetype_table));
    used_words = (uint64_t*)malloc((CHUNK_SLOTS / 64) * sizeof(*used_words));
    id_values = (uint32_t*)malloc(CHUNK_SLOTS * sizeof(*id_values));
    record_values = (uintptr_t*)malloc(CHUNK_SLOTS * sizeof(*record_values));
    if (!snapshot->entities || !snapshot->archetypes || !archetype_table ||
        !used_words || !id_values || !record_values) {
        error = "entity snapshot allocation failed";
        goto done;
    }

    for (start = 0; start < capacity; start += CHUNK_SLOTS) {
        const size_t slots = (size_t)(capacity - start < CHUNK_SLOTS ? capacity - start : CHUNK_SLOTS);
        const size_t words = (slots + 63) / 64;
        size_t i;
        if (!read(used + (uintptr_t)(start / 64) * 8, used_words, words * 8)) {
            error = "entity occupancy bits unreadable";
            goto done;
        }
        if (!read(ids + (uintptr_t)start * 4, id_values, slots * 4)) {
            error = "entity id array unreadable";
            goto done;
        }
        if (!read(records + (uintptr_t)start * 8, record_values, slots * 8)) {
            error = "entity record array unreadable";
            goto done;
        }
        for (i = 0; i < slots; ++i) {
            struct EcsEntity* entity;
            uintptr_t archetype_address = 0;
            if (!(used_words[i >> 6] >> (i & 63) & 1) || !id_values[i]) continue;
            entity = &snapshot->entities[snapshot->entity_count++];
            entity->id = id_values[i];
            entity->record = record_values[i];
            entity->archetype = ECS_NO_ARCHETYPE;
            if (entity->id < ECS_FIRST_NON_PLAYER) ++snapshot->player_count;
            if (record_values[i] && record_values[i] <= UINTPTR_MAX - 0x20 &&
                read(record_values[i] + 0x18, &archetype_address, sizeof(archetype_address)) &&
                archetype_address)
                entity->archetype = find_archetype(read, snapshot, archetype_table,
                                                   archetype_address);
            if (entity->archetype == ECS_NO_ARCHETYPE) ++snapshot->unreadable;
        }
    }

done:
    free(archetype_table);
    free(used_words);
    free(id_values);
    free(record_values);
    if (error) {
        const uint64_t kept = snapshot->capacity;
        EcsSnapshotFree(snapshot);
        snapshot->registry = registry;
        snapshot->capacity = kept;
    }
    return error;
}

void EcsSnapshotFree(struct EcsSnapshot* snapshot) {
    free(snapshot->entities);
    free(snapshot->archetypes);
    memset(snapshot, 0, sizeof(*snapshot));
}

int EcsHasType(const struct EcsSnapshot* snapshot, const struct EcsEntity* entity,
               unsigned type) {
    if (!entity || entity->archetype == ECS_NO_ARCHETYPE || type >= ECS_TYPE_BITS)
        return 0;
    return (int)(snapshot->archetypes[entity->archetype].bits[type >> 6] >> (type & 63) & 1);
}
