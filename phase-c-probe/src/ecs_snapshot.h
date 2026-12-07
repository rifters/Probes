#ifndef PHASE_C_ECS_SNAPSHOT_H
#define PHASE_C_ECS_SNAPSHOT_H

#include <stddef.h>
#include <stdint.h>

/* A copy of one ECS registry's entity table, read through a non-faulting reader.
   Layout from Quick Deposit's WalkEntities; +0x158 and +0x188 also appear in the
   GetEntity code that matched build 1317040:
     registry + 0x150 -> occupancy bits      registry + 0x158  capacity
     registry + 0x170 -> entity ids (u32)    registry + 0x188 -> entity records
     record + 0x18    -> archetype, whose first 640 bits are its component types */

#define ECS_TYPE_BITS 640u
#define ECS_TYPE_WORDS 10u
#define ECS_FIRST_NON_PLAYER 0x400u /* player entities use ids 1..0x3ff */
#define ECS_MAX_CAPACITY (1u << 22)
#define ECS_NO_ARCHETYPE UINT32_MAX

typedef int (*EcsRead)(uintptr_t address, void* output, size_t length);

struct EcsArchetype {
    uintptr_t address;
    uint64_t bits[ECS_TYPE_WORDS];
    unsigned type_count;
};

struct EcsEntity {
    uintptr_t record;
    uint32_t id;
    uint32_t archetype; /* index into archetypes, or ECS_NO_ARCHETYPE */
};

struct EcsSnapshot {
    uintptr_t registry;
    uint64_t capacity;
    struct EcsEntity* entities;
    size_t entity_count;
    size_t player_count;
    size_t unreadable;  /* entities whose archetype could not be read */
    struct EcsArchetype* archetypes;
    size_t archetype_count;
};

/* Fills snapshot; returns NULL or a static reason. Free with EcsSnapshotFree. */
const char* EcsSnapshotRead(EcsRead read, uintptr_t registry,
                            struct EcsSnapshot* snapshot);
void EcsSnapshotFree(struct EcsSnapshot* snapshot);

int EcsHasType(const struct EcsSnapshot* snapshot, const struct EcsEntity* entity,
               unsigned type);

#endif
