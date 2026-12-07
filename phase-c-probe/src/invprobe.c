/* Phase D step 1 probe: finds inventories that hold Wood Logs and logs their
   raw slot bytes. It reads game memory and calls two game lookup functions; it
   never writes game data. */
#include <windows.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "callsite_redirect.h"
#include "client_chain.h"
#include "code_memory.h"
#include "direct_hook.h"
#include "ecs_snapshot.h"
#include "fault_guard.h"
#include "inventory_layout.h"
#include "invprobe_host.h"

#define PROBE_VERSION "0.1.0"
#define EXPECTED_GAME_TIMESTAMP 1796228141u
#define EXPECTED_IMAGE_SIZE 44544000u
#define WOOD_LOGS_ID 0x2b0cf1d5u /* Material_T1_Wood_Logs in the Kiln catalog */
#define EXPECTED_WOOD_COUNT 7u
#define EXPECTED_OTHER_COUNT 3u

#define MAX_REGISTRIES 16
#define MAX_HITS 256
#define MAX_OWNERS 64
#define MAX_OTHER_HITS_LOGGED 16
#define MAX_PAGES 17
#define MAX_NAME_CANDIDATES 64
#define MAX_FAULTS_PER_SCAN 64u
#define MAX_FAULTS_TOTAL 2000
#define MAX_STORE_CAPACITY 65536u
#define MAX_TEXT_LENGTH 256u
#define SEEN_CAPACITY 128

#ifdef PHASE_D_TEST_HOST
#define POLL_INTERVAL_MS 20u
#define STATUS_INTERVAL_MS 500u
#define SEARCH_PAUSE_MS 300u
#define PAGES_INTERVAL_MS 200u
#define SLICE_BUDGET_US 0u /* every slice stops after 64 entities */
#else
#define POLL_INTERVAL_MS 250u
#define STATUS_INTERVAL_MS 10000u
#define SEARCH_PAUSE_MS 15000u   /* after a full search pass that confirmed nothing */
#define PAGES_INTERVAL_MS 5000u  /* once the Inventory component type is known */
#define SLICE_BUDGET_US 25000u   /* longest one search slice may hold up a frame */
#endif

typedef void (*UiCommandLoopFn)(void*);
typedef uintptr_t (*ViewInitFn)(void*, void*, uintptr_t, uintptr_t);
typedef void** (*GetComponentFn)(void** out16, void* registry, void* accessor,
                                 uint32_t entity);
typedef void* (*GetEntityFn)(void** iter, uint32_t entity);

enum { SCAN_IDLE, SCAN_REQUESTED, SCAN_RUNNING, SCAN_DONE };

struct hit {
    uintptr_t registry;
    uintptr_t data;
    uint32_t entity;
    uint16_t type;
    uint8_t offset;
    unsigned char bytes[INV_PAGE_SIZE];
};

struct page {
    uint32_t entity;
    uint8_t kind;
    uint8_t readable;
    unsigned char bytes[INV_PAGE_SIZE];
};

struct name_candidate {
    uint16_t type;
    uint64_t value;
};

struct owner {
    uint32_t entity;
    uint16_t setup_type;
    unsigned char setup[INV_SETUP_SIZE];
    struct InvLinks links;
    int page_count;
    struct page pages[MAX_PAGES];
    int name_count;
    struct name_candidate names[MAX_NAME_CANDIDATES];
};

struct summary {
    uintptr_t registry;
    const char* error;
    uint64_t capacity;
    size_t entities, players, archetypes, unreadable;
    unsigned long lookups, components, faults;
    unsigned table_checked, table_ok;
};

struct scan_result {
    int search;         /* this scan was a slice of the search for the Inventory type */
    int summary_valid;  /* summary describes a registry that was finished or skipped */
    struct summary summary;
    int pass_complete;  /* the search has been through every known registry */
    int pass_aligned_hits;
    int hit_count, hits_dropped;
    struct hit hits[MAX_HITS];
    int owner_count, owners_dropped;
    struct owner owners[MAX_OWNERS];
    int orphan_count;
    int orphans[MAX_HITS]; /* indices into hits */
    int inventory_type, setup_type;
    uintptr_t inventory_registry;
    unsigned long faults;
    unsigned long elapsed_us;
};

static HMODULE own_module;
static struct InvProbeAddresses addresses;
static const char* const view_site_names[INVPROBE_VIEW_SITES] = {
    "client_cursor", "render_collection_models", "local_player_ui_render_setup",
    "setup_actionbar", "inventory_setup", "inventory_setup_init"
};

static volatile LONG stop_requested;
static PVOID volatile original_ui_command_loop;
static volatile LONG callback_count;
static PVOID volatile captured_app;
static PVOID volatile captured_ui;
static PVOID volatile captured_client;
static PVOID volatile captured_reason;

static PVOID volatile view_previous[INVPROBE_VIEW_SITES];
static volatile LONG view_calls;
static PVOID volatile seen_registries[MAX_REGISTRIES];

/* The UI thread owns result while a scan is RUNNING, the probe thread otherwise.
   Everything in the block below is touched by the UI thread only. */
static volatile LONG scan_state;
static struct scan_result result;
static uintptr_t scan_client;
static int known_inventory_type = -1;
static int known_setup_type = -1;
static uintptr_t known_registry;
static int search_slot;
static size_t search_next;
static struct EcsSnapshot search_snapshot;
static int search_snapshot_valid;
static struct summary search_summary;
static int pass_aligned_hits;
static unsigned char bad_slot[MAX_REGISTRIES];
static struct summary* current_summary;

/* ---- logging ---------------------------------------------------------- */

static void append_log(HANDLE file, const char* text) {
    DWORD written = 0;
    const DWORD size = (DWORD)strlen(text);
    if (!WriteFile(file, text, size, &written, NULL) || written != size)
        OutputDebugStringA("Phase D inventory probe: log write failed\n");
}

static void log_line(HANDLE file, const char* format, ...) {
    char line[1024];
    va_list arguments;
    int length;
    va_start(arguments, format);
    length = vsnprintf(line, sizeof(line) - 2, format, arguments);
    va_end(arguments);
    if (length < 0) return;
    if ((size_t)length > sizeof(line) - 3) length = (int)sizeof(line) - 3;
    memcpy(line + length, "\r\n", 3);
    append_log(file, line);
}

static HANDLE open_log(void) {
    WCHAR path[32768];
    DWORD length = GetModuleFileNameW(own_module, path,
                                      (DWORD)(sizeof(path) / sizeof(path[0])));
    if (!length || length >= sizeof(path) / sizeof(path[0])) return INVALID_HANDLE_VALUE;
    while (length && path[length - 1] != L'\\' && path[length - 1] != L'/') --length;
    if (!length || length + 24 >= sizeof(path) / sizeof(path[0]))
        return INVALID_HANDLE_VALUE;
    wcscpy(path + length, L"phase-d-invprobe.log");
    return CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
}

static const char* hex_bytes(char* output, size_t output_size,
                             const unsigned char* bytes, size_t count) {
    size_t i, used = 0;
    output[0] = '\0';
    for (i = 0; i < count && used + 4 <= output_size; ++i)
        used += (size_t)snprintf(output + used, output_size - used, "%s%02X",
                                 i ? " " : "", bytes[i]);
    return output;
}

static uint32_t u32_at(const unsigned char* bytes) {
    uint32_t value;
    memcpy(&value, bytes, sizeof(value));
    return value;
}

static uint64_t now_us(void) {
    static LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (uint64_t)(counter.QuadPart / frequency.QuadPart) * 1000000u +
           (uint64_t)(counter.QuadPart % frequency.QuadPart) * 1000000u /
               (uint64_t)frequency.QuadPart;
}

/* ---- ViewInit calls (any game thread) --------------------------------- */

/* ViewInit(iter, ...): *(*iter + 0x30) is the calling system's ECS registry. */
static void learn_registry(void* iter) {
    uintptr_t description = 0, registry = 0;
    int i;
    if (!CodeCopy((uintptr_t)iter, &description, sizeof(description)) ||
        !description || description > UINTPTR_MAX - 0x38 ||
        !CodeCopy(description + 0x30, &registry, sizeof(registry)) || !registry)
        return;
    for (i = 0; i < MAX_REGISTRIES; ++i) {
        const PVOID current = InterlockedCompareExchangePointer(
            &seen_registries[i], (PVOID)registry, NULL);
        if (!current || current == (PVOID)registry) return;
    }
}

#define VIEW_DETOUR(n) \
    static uintptr_t view_detour_##n(void* iter, void* view, uintptr_t size, \
                                     uintptr_t extra) { \
        InterlockedIncrement(&view_calls); \
        learn_registry(iter); \
        return ((ViewInitFn)InterlockedCompareExchangePointer( \
            &view_previous[n], NULL, NULL))(iter, view, size, extra); \
    }
VIEW_DETOUR(0) VIEW_DETOUR(1) VIEW_DETOUR(2) VIEW_DETOUR(3) VIEW_DETOUR(4) VIEW_DETOUR(5)
static void* const view_detours[INVPROBE_VIEW_SITES] = {
    (void*)&view_detour_0, (void*)&view_detour_1, (void*)&view_detour_2,
    (void*)&view_detour_3, (void*)&view_detour_4, (void*)&view_detour_5
};

/* ---- scanning (game UI thread) ---------------------------------------- */

/* The three functions below run inside FaultGuardCall4, so a bad pointer fails
   the lookup instead of crashing the game. */
static uintptr_t guarded_copy(uintptr_t destination, uintptr_t source,
                              uintptr_t length, uintptr_t unused) {
    (void)unused;
    memcpy((void*)destination, (const void*)source, (size_t)length);
    return 1;
}

static uintptr_t guarded_component(uintptr_t registry, uintptr_t type,
                                   uintptr_t entity, uintptr_t buffer) {
    void* out[2] = {NULL, NULL};
    uint64_t accessor = (uint16_t)type;
    void** got = ((GetComponentFn)addresses.get_component)(
        out, (void*)registry, &accessor, (uint32_t)entity);
    const unsigned char* data = got ? (const unsigned char*)*got : NULL;
    size_t available;
    if (!data) return 0;
    /* A component can be smaller than 96 bytes: never read past its page. */
    available = 0x1000 - ((uintptr_t)data & 0xfff);
    if (available > INV_PAGE_SIZE) available = INV_PAGE_SIZE;
    memset((void*)buffer, 0, INV_PAGE_SIZE);
    memcpy((void*)buffer, data, available);
    return (uintptr_t)data;
}

static uintptr_t guarded_entity(uintptr_t registry, uintptr_t entity,
                                uintptr_t unused_a, uintptr_t unused_b) {
    unsigned char description[0x40];
    void* iter[2];
    (void)unused_a; (void)unused_b;
    memset(description, 0, sizeof(description));
    memcpy(description + 0x30, &registry, sizeof(registry));
    iter[0] = description;
    iter[1] = NULL;
    return (uintptr_t)((GetEntityFn)addresses.get_entity)(iter, (uint32_t)entity);
}

static void count_fault(void) {
    ++result.faults;
    if (current_summary) ++current_summary->faults;
}

static int ui_thread_read(uintptr_t address, void* output, size_t length) {
    uintptr_t ignored;
    if (!address) return 0;
    if (FaultGuardCall4((uintptr_t)&guarded_copy, (uintptr_t)output, address,
                        length, 0, &ignored))
        return 1;
    count_fault();
    return 0;
}

/* Component data of (entity, type) copied into buffer; 0 if it has none. */
static uintptr_t fetch(uintptr_t registry, unsigned type, uint32_t entity,
                       unsigned char* buffer) {
    uintptr_t data = 0;
    if (current_summary) ++current_summary->lookups;
    if (!FaultGuardCall4((uintptr_t)&guarded_component, registry, type, entity,
                         (uintptr_t)buffer, &data)) {
        count_fault();
        return 0;
    }
    if (data && current_summary) ++current_summary->components;
    return data;
}

/* Compares a few entity records from the table read with what GetEntity says. */
static void check_table(struct summary* summary, const struct EcsSnapshot* snapshot) {
    const size_t step = snapshot->entity_count > 8 ? snapshot->entity_count / 8 : 1;
    size_t i;
    for (i = 0; i < snapshot->entity_count && summary->table_checked < 8; i += step) {
        uintptr_t record = 0;
        ++summary->table_checked;
        if (!FaultGuardCall4((uintptr_t)&guarded_entity, snapshot->registry,
                             snapshot->entities[i].id, 0, 0, &record))
            count_fault();
        else if (record && record == snapshot->entities[i].record)
            ++summary->table_ok;
    }
}

static const char* read_table(uintptr_t registry, struct EcsSnapshot* snapshot,
                              struct summary* summary) {
    memset(summary, 0, sizeof(*summary));
    summary->registry = registry;
    current_summary = summary;
    summary->error = EcsSnapshotRead(ui_thread_read, registry, snapshot);
    summary->capacity = snapshot->capacity;
    if (summary->error) return summary->error;
    summary->entities = snapshot->entity_count;
    summary->players = snapshot->player_count;
    summary->archetypes = snapshot->archetype_count;
    summary->unreadable = snapshot->unreadable;
    check_table(summary, snapshot);
    if (summary->table_checked && !summary->table_ok)
        summary->error = "entity table read does not agree with GetEntity; "
                         "table layout differs on this build";
    return summary->error;
}

static int is_slot_aligned(const struct hit* hit) {
    return hit->offset % INV_SLOT_SIZE == 0;
}

static void check_component(uintptr_t registry, unsigned type, uint32_t entity) {
    unsigned char bytes[INV_PAGE_SIZE];
    const uintptr_t data = fetch(registry, type, entity, bytes);
    struct hit* hit;
    unsigned offset;
    if (!data) return;
    for (offset = 0; offset + 4 <= INV_PAGE_SIZE; offset += 4)
        if (u32_at(bytes + offset) == WOOD_LOGS_ID) break;
    if (offset + 4 > INV_PAGE_SIZE) return;
    if (result.hit_count == MAX_HITS) {
        ++result.hits_dropped;
        return;
    }
    hit = &result.hits[result.hit_count++];
    hit->registry = registry;
    hit->data = data;
    hit->entity = entity;
    hit->type = (uint16_t)type;
    hit->offset = (uint8_t)offset;
    memcpy(hit->bytes, bytes, INV_PAGE_SIZE);
}

static int is_inventory_hit(uint32_t entity) {
    int h;
    for (h = 0; h < result.hit_count; ++h)
        if (result.hits[h].entity == entity && is_slot_aligned(&result.hits[h]) &&
            result.hits[h].type == known_inventory_type)
            return 1;
    return 0;
}

static void fill_owner(const struct EcsSnapshot* snapshot, const struct EcsEntity* entity,
                       unsigned setup_type, const unsigned char* setup,
                       const struct InvLinks* links) {
    struct owner* owner;
    unsigned char bytes[INV_PAGE_SIZE];
    unsigned i, type;
    int own_page_listed = 0;
    if (result.owner_count == MAX_OWNERS) {
        ++result.owners_dropped;
        return;
    }
    owner = &result.owners[result.owner_count++];
    memset(owner, 0, sizeof(*owner));
    owner->entity = entity->id;
    owner->setup_type = (uint16_t)setup_type;
    memcpy(owner->setup, setup, INV_SETUP_SIZE);
    owner->links = *links;
    for (i = 0; i < INV_LINKS; ++i) own_page_listed |= links->entity[i] == entity->id;
    for (i = 0; i <= INV_LINKS; ++i) {
        struct page* page;
        uint32_t id;
        uint8_t kind;
        if (i == 0) { /* the owner's own 8 slots, when its setup has no link to itself */
            if (own_page_listed) continue;
            id = entity->id;
            kind = 0;
        } else {
            id = links->entity[i - 1];
            kind = links->kind[i - 1];
            if (!id) continue;
        }
        page = &owner->pages[owner->page_count++];
        page->entity = id;
        page->kind = kind;
        page->readable = fetch(snapshot->registry, (unsigned)known_inventory_type, id,
                               page->bytes) != 0;
    }
    for (type = 0; type < ECS_TYPE_BITS && owner->name_count < MAX_NAME_CANDIDATES; ++type) {
        uint64_t value;
        if (!EcsHasType(snapshot, entity, type) || type == setup_type ||
            (int)type == known_inventory_type ||
            !fetch(snapshot->registry, type, entity->id, bytes))
            continue;
        memcpy(&value, bytes, sizeof(value));
        if (!value) continue;
        owner->names[owner->name_count].type = (uint16_t)type;
        owner->names[owner->name_count].value = value;
        ++owner->name_count;
    }
}

/* Whether component `type` of entity is an InventorySetup of an inventory that
   holds Wood Logs: its links lead to entities with an Inventory, and one of
   them (or the entity itself) is a page we found. */
static int try_owner(const struct EcsSnapshot* snapshot, const struct EcsEntity* entity,
                     unsigned type) {
    unsigned char setup[INV_PAGE_SIZE], page[INV_PAGE_SIZE];
    struct InvLinks links;
    unsigned i;
    int verified = 0, holds_wood = is_inventory_hit(entity->id);
    if (!fetch(snapshot->registry, type, entity->id, setup) ||
        InvParseLinks(setup, sizeof(setup), &links) <= 0)
        return 0;
    for (i = 0; i < INV_LINKS; ++i) {
        if (!links.entity[i]) continue;
        if (!fetch(snapshot->registry, (unsigned)known_inventory_type, links.entity[i], page)) {
            links.entity[i] = 0;
            links.kind[i] = 0;
            continue;
        }
        ++verified;
        holds_wood |= is_inventory_hit(links.entity[i]);
    }
    if (!verified || !holds_wood) return 0;
    fill_owner(snapshot, entity, type, setup, &links);
    known_setup_type = (int)type;
    return 1;
}

/* Every owner has an Inventory of its own, so only those entities are checked. */
static void find_owners(const struct EcsSnapshot* snapshot) {
    size_t e;
    int h, o;
    unsigned i;
    for (e = 0; e < snapshot->entity_count; ++e) {
        const struct EcsEntity* entity = &snapshot->entities[e];
        unsigned type;
        if (!EcsHasType(snapshot, entity, (unsigned)known_inventory_type)) continue;
        if (known_setup_type >= 0) {
            if (EcsHasType(snapshot, entity, (unsigned)known_setup_type))
                try_owner(snapshot, entity, (unsigned)known_setup_type);
            continue;
        }
        for (type = 0; type < ECS_TYPE_BITS; ++type)
            if ((int)type != known_inventory_type && EcsHasType(snapshot, entity, type) &&
                try_owner(snapshot, entity, type))
                break;
    }
    for (h = 0; h < result.hit_count; ++h) {
        const struct hit* hit = &result.hits[h];
        int owned = 0;
        if (!is_slot_aligned(hit) || hit->type != known_inventory_type) continue;
        for (o = 0; o < result.owner_count && !owned; ++o) {
            owned = result.owners[o].entity == hit->entity;
            for (i = 0; i < INV_LINKS; ++i)
                owned |= result.owners[o].links.entity[i] == hit->entity;
        }
        if (!owned) result.orphans[result.orphan_count++] = h;
    }
}

static void finish_search_registry(int advance) {
    result.summary = search_summary;
    result.summary_valid = 1;
    if (search_summary.error && search_slot < MAX_REGISTRIES) bad_slot[search_slot] = 1;
    EcsSnapshotFree(&search_snapshot);
    search_snapshot_valid = 0;
    search_next = 0;
    if (advance) ++search_slot;
}

static void reset_search(void) {
    EcsSnapshotFree(&search_snapshot);
    search_snapshot_valid = 0;
    search_next = 0;
    search_slot = 0;
    pass_aligned_hits = 0;
    known_inventory_type = -1;
    known_setup_type = -1;
    known_registry = 0;
}

/* One slice of the search for the Inventory component type: every component of
   every entity is checked for the Wood Logs id, a bounded amount per frame. */
static void search_slice(void) {
    uintptr_t registry = 0;
    uint64_t started;
    size_t n;
    int h, earlier;

    result.search = 1;
    while (search_slot < MAX_REGISTRIES) {
        registry = (uintptr_t)InterlockedCompareExchangePointer(
            &seen_registries[search_slot], NULL, NULL);
        if (!registry) break;
        for (earlier = 0; earlier < search_slot; ++earlier)
            if ((uintptr_t)InterlockedCompareExchangePointer(
                    &seen_registries[earlier], NULL, NULL) == registry)
                break;
        if (!bad_slot[search_slot] && earlier == search_slot) break;
        ++search_slot;
        registry = 0;
    }
    if (!registry) { /* been through every registry */
        result.pass_complete = 1;
        result.pass_aligned_hits = pass_aligned_hits;
        pass_aligned_hits = 0;
        search_slot = 0;
        return;
    }
    if (!search_snapshot_valid) {
        if (read_table(registry, &search_snapshot, &search_summary) ||
            !search_snapshot.entity_count) {
            finish_search_registry(1);
            return;
        }
        search_snapshot_valid = 1;
    }
    current_summary = &search_summary;
    started = now_us();
    for (n = search_next; n < search_snapshot.entity_count; ++n) {
        const struct EcsEntity* entity = &search_snapshot.entities[n];
        unsigned word;
        if (entity->archetype != ECS_NO_ARCHETYPE) {
            for (word = 0; word < ECS_TYPE_WORDS; ++word) {
                uint64_t bits = search_snapshot.archetypes[entity->archetype].bits[word];
                while (bits) {
                    const unsigned bit = (unsigned)__builtin_ctzll(bits);
                    bits &= bits - 1;
                    check_component(registry, word * 64 + bit, entity->id);
                }
            }
        }
        if (result.faults > MAX_FAULTS_PER_SCAN ||
            ((n & 63) == 63 && now_us() - started + 1 > SLICE_BUDGET_US)) {
            ++n;
            break;
        }
    }
    search_next = n;
    if (result.faults > MAX_FAULTS_PER_SCAN) {
        search_summary.error = "more than 64 lookups faulted; registry skipped";
        finish_search_registry(1);
        return;
    }
    /* A slot-aligned hit is an Inventory only if an InventorySetup leads to it. */
    for (h = 0; h < result.hit_count && known_inventory_type < 0; ++h) {
        int before;
        if (!is_slot_aligned(&result.hits[h])) continue;
        for (before = 0; before < h; ++before)
            if (is_slot_aligned(&result.hits[before]) &&
                result.hits[before].type == result.hits[h].type)
                break;
        if (before < h) continue; /* this type was already tried */
        ++pass_aligned_hits;
        known_inventory_type = result.hits[h].type;
        find_owners(&search_snapshot);
        if (result.owner_count) {
            known_registry = registry;
        } else {
            known_inventory_type = -1;
            known_setup_type = -1;
            result.orphan_count = 0;
        }
    }
    if (known_inventory_type >= 0)
        finish_search_registry(0);
    else if (search_next >= search_snapshot.entity_count)
        finish_search_registry(1);
}

/* Once the Inventory type is known: re-read every inventory that holds Wood Logs. */
static void scan_pages(void) {
    struct EcsSnapshot snapshot;
    size_t n;
    result.summary_valid = 1;
    if (read_table(known_registry, &snapshot, &result.summary)) {
        EcsSnapshotFree(&snapshot);
        reset_search(); /* the registry went away: search again */
        return;
    }
    for (n = 0; n < snapshot.entity_count && result.faults <= MAX_FAULTS_PER_SCAN; ++n)
        if (EcsHasType(&snapshot, &snapshot.entities[n], (unsigned)known_inventory_type))
            check_component(known_registry, (unsigned)known_inventory_type,
                            snapshot.entities[n].id);
    find_owners(&snapshot);
    EcsSnapshotFree(&snapshot);
    if (result.faults > MAX_FAULTS_PER_SCAN) {
        result.summary.error = "more than 64 lookups faulted; searching again";
        reset_search();
    }
}

static void run_scan(void) {
    const uint64_t started = now_us();
    memset(&result, 0, sizeof(result));
    if (known_inventory_type >= 0)
        scan_pages();
    else
        search_slice();
    current_summary = NULL;
    result.inventory_type = known_inventory_type;
    result.setup_type = known_setup_type;
    result.inventory_registry = known_registry;
    result.elapsed_us = (unsigned long)(now_us() - started);
}

/* Runs on the game's UI thread once per UiCommandLoop call. */
static void ui_command_loop_hook(void* app) {
    const UiCommandLoopFn next = (UiCommandLoopFn)InterlockedCompareExchangePointer(
        &original_ui_command_loop, NULL, NULL);
    uintptr_t ui = 0, client = 0;
    const char* reason = app
        ? ResolveClientFromApp(CodeCopy, (uintptr_t)app, &ui, &client)
        : "UiCommandLoop app argument is null";
    int i;
    InterlockedExchangePointer(&captured_app, app);
    InterlockedExchangePointer(&captured_ui, (PVOID)ui);
    InterlockedExchangePointer(&captured_client, (PVOID)client);
    InterlockedExchangePointer(&captured_reason, (PVOID)(uintptr_t)reason);
    InterlockedIncrement(&callback_count);
    if (client != scan_client) { /* another world: forget what belonged to the old one */
        for (i = 0; i < MAX_REGISTRIES; ++i) {
            InterlockedExchangePointer(&seen_registries[i], NULL);
            bad_slot[i] = 0;
        }
        reset_search();
        scan_client = client;
    }
    if (client && InterlockedCompareExchange(&scan_state, SCAN_RUNNING,
                                             SCAN_REQUESTED) == SCAN_REQUESTED) {
        run_scan();
        InterlockedExchange(&scan_state, SCAN_DONE);
    }
    next(app);
}

/* ---- setup (probe thread) --------------------------------------------- */

#ifdef PHASE_D_TEST_HOST
static const char* resolve_addresses(HANDLE log) {
    char value[32];
    const DWORD length =
        GetEnvironmentVariableA("PHASE_D_TEST_HOST", value, sizeof(value));
    const struct InvProbeAddresses* host;
    if (!length || length >= sizeof(value)) return "PHASE_D_TEST_HOST is not set";
    host = (const struct InvProbeAddresses*)(uintptr_t)strtoull(value, NULL, 16);
    if (!host) return "PHASE_D_TEST_HOST is invalid";
    addresses = *host;
    log_line(log, "[test] simulated host build; not for use in the game");
    return NULL;
}
#else
static const char* check_function(HANDLE log, const char* name, uintptr_t address,
                                  uintptr_t image_base, const unsigned char* expected,
                                  size_t size) {
    unsigned char bytes[16];
    char text[64];
    if (!CodeCopy(address, bytes, sizeof(bytes))) return "a game function is unreadable";
    if (memcmp(bytes, expected, size) == 0) {
        log_line(log, "[fn] %s RVA=0x%08lx starts with the expected bytes", name,
                 (unsigned long)(address - image_base));
        return NULL;
    }
    log_line(log, "[fn] %s RVA=0x%08lx starts with: %s", name,
             (unsigned long)(address - image_base),
             hex_bytes(text, sizeof(text), bytes, sizeof(bytes)));
    if (bytes[0] == 0xe9 || (bytes[0] == 0x48 && bytes[1] == 0xb8) ||
        (bytes[0] == 0xff && bytes[1] == 0x25)) {
        log_line(log, "[fn] %s is hooked by another mod; calls go through that hook", name);
        return NULL;
    }
    return "a game function does not start with the expected bytes; not calling it";
}

static const char* resolve_addresses(HANDLE log) {
    static const uint32_t site_rvas[INVPROBE_VIEW_SITES] = {
        0x00296e2du, 0x00317af4u, 0x0038d800u, 0x0038dda7u, 0x0040c22eu, 0x0040c83au
    };
    static const unsigned char component_start[] = {
        0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9, 0xe8
    };
    static const unsigned char entity_start[] = {
        0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x01, 0x89, 0x54, 0x24, 0x38
    };
    const uintptr_t image_base = (uintptr_t)GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    const char* error;
    unsigned i;
    if (!CodeCopy(image_base, &dos, sizeof(dos)) ||
        dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        !CodeCopy(image_base + (uintptr_t)dos.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64)
        return "unsupported or unreadable game PE";
    log_line(log, "[game] timestamp=%lu image_size=%lu",
             (unsigned long)nt.FileHeader.TimeDateStamp,
             (unsigned long)nt.OptionalHeader.SizeOfImage);
    if (nt.FileHeader.TimeDateStamp != EXPECTED_GAME_TIMESTAMP ||
        nt.OptionalHeader.SizeOfImage != EXPECTED_IMAGE_SIZE)
        return "not Enshrouded build 1317040; nothing was hooked";
    addresses.ui_loop = image_base + 0x00856b60u;
    addresses.view_init = image_base + 0x009ce590u;
    addresses.get_component = image_base + 0x009b9520u;
    addresses.get_entity = image_base + 0x009b8fc0u;
    for (i = 0; i < INVPROBE_VIEW_SITES; ++i)
        addresses.view_sites[i] = image_base + site_rvas[i];
    error = check_function(log, "GetEntityComponent", addresses.get_component,
                           image_base, component_start, sizeof(component_start));
    if (!error)
        error = check_function(log, "GetEntity", addresses.get_entity, image_base,
                               entity_start, sizeof(entity_start));
    return error;
}
#endif

static const char* install_hooks(HANDLE log) {
    struct UiEntryHookInfo info;
    struct CallRedirect calls[INVPROBE_VIEW_SITES];
    HMODULE pinned = NULL;
    char bytes[64];
    const char* error;
    size_t redirected;
    unsigned i;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_PIN,
                            (LPCWSTR)&own_module, &pinned))
        return "could not pin probe DLL for hook lifetime";
    if (!FaultGuardInstall()) return "could not register the fault guard";

    memset(calls, 0, sizeof(calls));
    for (i = 0; i < INVPROBE_VIEW_SITES; ++i) {
        calls[i].site = addresses.view_sites[i];
        calls[i].detour = view_detours[i];
        calls[i].previous = &view_previous[i];
    }
    redirected = RedirectCalls(calls, INVPROBE_VIEW_SITES, addresses.view_init);
    for (i = 0; i < INVPROBE_VIEW_SITES; ++i) {
        if (calls[i].error)
            log_line(log, "[viewinit] %s: not redirected: %s (bytes %s)",
                     view_site_names[i], calls[i].error,
                     hex_bytes(bytes, sizeof(bytes), calls[i].before, 5));
        else if (calls[i].chained)
            log_line(log, "[viewinit] %s: redirected; the redirect another mod put "
                          "there (to 0x%llx) stays in the chain",
                     view_site_names[i], (unsigned long long)calls[i].previous_target);
        else
            log_line(log, "[viewinit] %s: redirected", view_site_names[i]);
    }
    log_line(log, "[viewinit] %u of %u calls redirected", (unsigned)redirected,
             INVPROBE_VIEW_SITES);
    if (!redirected)
        return "no ViewInit call could be redirected; the ECS registry cannot be learned";

    error = InstallUiEntryHook((void*)addresses.ui_loop, (void*)&ui_command_loop_hook,
                               &original_ui_command_loop, &info);
    log_line(log, "[entry] state=%s; bytes=%s", UiEntryKindName(info.kind),
             hex_bytes(bytes, sizeof(bytes), info.before, sizeof(info.before)));
    if (info.existing_destination)
        log_line(log, "[entry] existing hook leads to 0x%llx; it stays in the chain",
                 (unsigned long long)info.existing_destination);
    if (error) return error;
    log_line(log, "[hook] installed at UiCommandLoop entry");
    return NULL;
}

/* ---- reporting (probe thread) ----------------------------------------- */

struct seen_entry {
    uint32_t entity;
    uint32_t kind;
    uint64_t hash;
};

struct report_state {
    struct seen_entry seen[SEEN_CAPACITY];
    int seen_count, seen_next;
    int logged_inventory_type;
    int inventory_type;
    unsigned long passes;
    const char* last_pages_error;
    int other_hits_logged; /* hits in components that are not the Inventory */
};

static uint64_t mix(uint64_t hash, const void* data, size_t size) {
    const unsigned char* bytes = (const unsigned char*)data;
    size_t i;
    for (i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

/* Returns 1 if (entity, kind) was last logged with this same hash. */
static int already_logged(struct report_state* state, uint32_t entity, uint32_t kind,
                          uint64_t hash) {
    int i;
    for (i = 0; i < state->seen_count; ++i) {
        if (state->seen[i].entity != entity || state->seen[i].kind != kind) continue;
        if (state->seen[i].hash == hash) return 1;
        state->seen[i].hash = hash;
        return 0;
    }
    if (state->seen_count < SEEN_CAPACITY) {
        i = state->seen_count++;
    } else {
        i = state->seen_next;
        state->seen_next = (state->seen_next + 1) % SEEN_CAPACITY;
    }
    state->seen[i].entity = entity;
    state->seen[i].kind = kind;
    state->seen[i].hash = hash;
    return 0;
}

static unsigned log_slots(HANDLE log, const unsigned char* bytes) {
    char text[64];
    unsigned slot, used = 0;
    for (slot = 0; slot < INV_SLOTS; ++slot) {
        const unsigned char* at = bytes + slot * INV_SLOT_SIZE;
        if (!InvSlotUsed(at, INV_SLOT_SIZE)) continue;
        ++used;
        log_line(log, "[slot]   %u at +0x%02x: %s   u32: 0x%08lx %lu %lu%s", slot,
                 slot * INV_SLOT_SIZE, hex_bytes(text, sizeof(text), at, INV_SLOT_SIZE),
                 (unsigned long)u32_at(at), (unsigned long)u32_at(at + 4),
                 (unsigned long)u32_at(at + 8),
                 u32_at(at) == WOOD_LOGS_ID ? "   <- Wood Logs id" : "");
    }
    if (used < INV_SLOTS)
        log_line(log, "[slot]   %u of 8 slots are all zero", INV_SLOTS - used);
    return used;
}

struct slot_ref {
    uint32_t page;
    unsigned slot;
    const unsigned char* bytes;
};

static int collect_slots(struct slot_ref* slots, int count, uint32_t page,
                         const unsigned char* bytes) {
    unsigned slot;
    for (slot = 0; slot < INV_SLOTS; ++slot) {
        const unsigned char* at = bytes + slot * INV_SLOT_SIZE;
        if (!InvSlotUsed(at, INV_SLOT_SIZE)) continue;
        slots[count].page = page;
        slots[count].slot = slot;
        slots[count].bytes = at;
        ++count;
    }
    return count;
}

/* Step 1's question: which slot offset holds 7 for Wood Logs and 3 for the
   other stack. */
static void log_count_verdict(HANDLE log, const char* what, uint32_t entity,
                              const struct slot_ref* slots, int slot_count) {
    int w, s, pairs = 0, wood_slots = 0;
    for (w = 0; w < slot_count; ++w) {
        if (u32_at(slots[w].bytes) != WOOD_LOGS_ID) continue;
        ++wood_slots;
        for (s = 0; s < slot_count; ++s) {
            struct InvValueMatch matches[8];
            char offsets[160];
            size_t count, m, used = 0;
            if (s == w || u32_at(slots[s].bytes) == WOOD_LOGS_ID) continue;
            count = InvFindValuePair(slots[w].bytes, slots[s].bytes, INV_SLOT_SIZE,
                                     EXPECTED_WOOD_COUNT, EXPECTED_OTHER_COUNT,
                                     matches, 8);
            if (!count) continue;
            ++pairs;
            offsets[0] = '\0';
            for (m = 0; m < count && used + 20 < sizeof(offsets); ++m)
                used += (size_t)snprintf(offsets + used, sizeof(offsets) - used,
                                         "%s+%u (%u-byte)", m ? ", " : "",
                                         matches[m].offset, matches[m].width);
            log_line(log, "[count] %s=%lu: the Wood Logs slot (page %lu slot %u) holds 7 "
                          "and page %lu slot %u (item id 0x%08lx) holds 3 at slot offset %s",
                     what, (unsigned long)entity, (unsigned long)slots[w].page,
                     slots[w].slot, (unsigned long)slots[s].page, slots[s].slot,
                     (unsigned long)u32_at(slots[s].bytes), offsets);
            if (count == 1 && matches[0].offset == 4 && matches[0].width == 4)
                log_line(log, "[count] RESULT %s=%lu: the count is the u32 at slot offset +4, "
                              "matching {u32 itemId, u32 count, u32 pide}; the u32 at +8 "
                              "(pide) is %lu for Wood Logs and %lu for the other stack",
                         what, (unsigned long)entity,
                         (unsigned long)u32_at(slots[w].bytes + 8),
                         (unsigned long)u32_at(slots[s].bytes + 8));
            else
                log_line(log, "[count] %s=%lu: more than one offset, or an unexpected one, "
                              "holds 7 and 3; see the raw slot bytes above",
                         what, (unsigned long)entity);
        }
    }
    if (wood_slots && !pairs)
        log_line(log, "[count] %s=%lu: %d Wood Logs slot(s), but no slot offset holds 7 "
                      "there and 3 in another of its %d used slots",
                 what, (unsigned long)entity, wood_slots, slot_count);
}

/* Looks the owners' candidate values up in the client's custom string store. */
static void log_names(HANDLE log, uintptr_t client, const unsigned char* wanted) {
    uintptr_t store = 0, used = 0, keys = 0, entries = 0;
    uint64_t capacity = 0, i;
    uint64_t* used_words = NULL;
    uint64_t* key_values = NULL;
    uintptr_t* entry_values = NULL;
    unsigned char resolved[MAX_OWNERS] = {0};
    size_t words;
    int o, n, any = 0;

    for (o = 0; o < result.owner_count; ++o) any |= wanted[o];
    if (!any) return;
    if (!client || !CodeCopy(client + 0xf0, &store, sizeof(store)) || !store ||
        !CodeCopy(store + 0x1a0, &capacity, sizeof(capacity)) || !capacity ||
        capacity > MAX_STORE_CAPACITY ||
        !CodeCopy(store + 0x198, &used, sizeof(used)) || !used ||
        !CodeCopy(store + 0x1b8, &keys, sizeof(keys)) || !keys ||
        !CodeCopy(store + 0x1d0, &entries, sizeof(entries)) || !entries) {
        log_line(log, "[name] custom string store not readable; names skipped");
        return;
    }
    words = (size_t)((capacity + 63) / 64);
    used_words = (uint64_t*)malloc(words * sizeof(*used_words));
    key_values = (uint64_t*)malloc((size_t)capacity * sizeof(*key_values));
    entry_values = (uintptr_t*)malloc((size_t)capacity * sizeof(*entry_values));
    if (used_words && key_values && entry_values &&
        CodeCopy(used, used_words, words * sizeof(*used_words)) &&
        CodeCopy(keys, key_values, (size_t)capacity * sizeof(*key_values)) &&
        CodeCopy(entries, entry_values, (size_t)capacity * sizeof(*entry_values))) {
        for (i = 0; i < capacity; ++i) {
            if (!(used_words[i >> 6] >> (i & 63) & 1) || !key_values[i]) continue;
            for (o = 0; o < result.owner_count; ++o) {
                const struct owner* owner = &result.owners[o];
                for (n = 0; wanted[o] && n < owner->name_count; ++n) {
                    char text[MAX_TEXT_LENGTH + 1];
                    uintptr_t pointer = 0;
                    uint64_t length = 0, c;
                    if (owner->names[n].value != key_values[i]) continue;
                    if (!entry_values[i] ||
                        !CodeCopy(entry_values[i] + 0x18, &pointer, sizeof(pointer)) ||
                        !CodeCopy(entry_values[i] + 0x20, &length, sizeof(length)) ||
                        !pointer || !length || length > MAX_TEXT_LENGTH ||
                        !CodeCopy(pointer, text, (size_t)length))
                        continue;
                    for (c = 0; c < length; ++c)
                        if ((unsigned char)text[c] < 0x20 || text[c] == 0x7f) text[c] = ' ';
                    text[length] = '\0';
                    log_line(log, "[name] owner=%lu component type=%u string id=%llu text=%s",
                             (unsigned long)owner->entity, owner->names[n].type,
                             (unsigned long long)key_values[i], text);
                    resolved[o] = 1;
                }
            }
        }
    } else {
        log_line(log, "[name] custom string store arrays not readable; names skipped");
    }
    for (o = 0; o < result.owner_count; ++o)
        if (wanted[o] && !resolved[o])
            log_line(log, "[name] owner=%lu: none of its %d component values is a custom "
                          "string id (no custom name, or not in the store)",
                     (unsigned long)result.owners[o].entity, result.owners[o].name_count);
    free(used_words);
    free(key_values);
    free(entry_values);
}

static void log_summary(HANDLE log, const struct summary* summary, const char* what) {
    if (summary->error)
        log_line(log, "[scan] registry=0x%llx capacity=%llu skipped: %s",
                 (unsigned long long)summary->registry,
                 (unsigned long long)summary->capacity, summary->error);
    else
        log_line(log, "[scan] %s registry=0x%llx entities=%lu (players=%lu, unreadable=%lu) "
                      "archetypes=%lu GetEntity check=%u/%u lookups=%lu components=%lu "
                      "faulted=%lu",
                 what, (unsigned long long)summary->registry,
                 (unsigned long)summary->entities, (unsigned long)summary->players,
                 (unsigned long)summary->unreadable, (unsigned long)summary->archetypes,
                 summary->table_ok, summary->table_checked, summary->lookups,
                 summary->components, summary->faults);
}

static void log_owner(HANDLE log, const struct owner* owner) {
    struct slot_ref slots[MAX_PAGES * INV_SLOTS];
    char text[320];
    size_t used = 0;
    int p, slot_count = 0;
    unsigned i;
    text[0] = '\0';
    for (i = 0; i < INV_LINKS && used + 24 < sizeof(text); ++i)
        if (owner->links.entity[i])
            used += (size_t)snprintf(text + used, sizeof(text) - used, " %lu:cat%u",
                                     (unsigned long)owner->links.entity[i],
                                     owner->links.kind[i]);
    log_line(log, "[owner] entity=%lu%s InventorySetup component type=%u links "
                  "(entity:category):%s",
             (unsigned long)owner->entity,
             owner->entity < ECS_FIRST_NON_PLAYER ? " (player)" : "", owner->setup_type,
             text);
    log_line(log, "[owner]   setup bytes: %s",
             hex_bytes(text, sizeof(text), owner->setup, INV_SETUP_SIZE));
    for (p = 0; p < owner->page_count; ++p) {
        const struct page* page = &owner->pages[p];
        if (!page->readable) {
            log_line(log, "[page] owner=%lu page entity=%lu category=%u: no Inventory "
                          "component",
                     (unsigned long)owner->entity, (unsigned long)page->entity, page->kind);
            continue;
        }
        if (!InvSlotUsed(page->bytes, INV_PAGE_SIZE)) {
            log_line(log, "[page] owner=%lu page entity=%lu category=%u: all 8 slots zero",
                     (unsigned long)owner->entity, (unsigned long)page->entity, page->kind);
            continue;
        }
        log_line(log, "[page] owner=%lu page entity=%lu category=%u",
                 (unsigned long)owner->entity, (unsigned long)page->entity, page->kind);
        log_slots(log, page->bytes);
        slot_count = collect_slots(slots, slot_count, page->entity, page->bytes);
    }
    log_count_verdict(log, "owner", owner->entity, slots, slot_count);
}

/* Returns the delay before the next scan, or -1 when scanning should stop. */
static int report_scan(HANDLE log, uintptr_t client, struct report_state* state) {
    unsigned char changed_owner[MAX_OWNERS] = {0};
    char text[320];
    const int quiet = state->passes >= 3 && state->passes % 8 != 0;
    int h, o, p;

    state->inventory_type = result.inventory_type;
    if (result.summary_valid) {
        if (result.search) {
            if (!quiet) log_summary(log, &result.summary, "searched");
        } else if (result.summary.error != state->last_pages_error) {
            if (result.summary.error) log_summary(log, &result.summary, "re-read");
            state->last_pages_error = result.summary.error;
        }
    }
    for (h = 0; h < result.hit_count; ++h) {
        const struct hit* hit = &result.hits[h];
        if (already_logged(state, hit->entity, hit->type,
                           mix(UINT64_C(14695981039346656037), hit->bytes, INV_PAGE_SIZE)))
            continue;
        if (result.inventory_type < 0 || hit->type != result.inventory_type ||
            !is_slot_aligned(hit)) {
            if (state->other_hits_logged == MAX_OTHER_HITS_LOGGED)
                log_line(log, "[hit] more components that are not inventories hold the id; "
                              "no longer listed");
            if (state->other_hits_logged++ >= MAX_OTHER_HITS_LOGGED) continue;
        }
        log_line(log, "[hit] registry=0x%llx entity=%lu component type=%u data=0x%llx: "
                      "Wood Logs id at +0x%02x%s",
                 (unsigned long long)hit->registry, (unsigned long)hit->entity, hit->type,
                 (unsigned long long)hit->data, hit->offset,
                 is_slot_aligned(hit) ? " (start of a 12-byte slot)"
                                      : " (not on a 12-byte slot boundary)");
        log_line(log, "[hit]   first 96 bytes: %s",
                 hex_bytes(text, sizeof(text), hit->bytes, INV_PAGE_SIZE));
    }
    if (result.hits_dropped)
        log_line(log, "[hit] %d more components hold the id; not listed", result.hits_dropped);
    if (result.inventory_type >= 0 && result.inventory_type != state->logged_inventory_type) {
        log_line(log, "[inventory] component type %d is the Inventory and type %d the "
                      "InventorySetup, in registry 0x%llx (took %lu us this frame)",
                 result.inventory_type, result.setup_type,
                 (unsigned long long)result.inventory_registry, result.elapsed_us);
        state->logged_inventory_type = result.inventory_type;
    }
    for (o = 0; o < result.owner_count; ++o) {
        const struct owner* owner = &result.owners[o];
        uint64_t hash = mix(UINT64_C(14695981039346656037), owner->setup, INV_SETUP_SIZE);
        for (p = 0; p < owner->page_count; ++p)
            hash = mix(hash, owner->pages[p].bytes, INV_PAGE_SIZE);
        if (already_logged(state, owner->entity, UINT32_MAX, hash)) continue;
        changed_owner[o] = 1;
        log_owner(log, owner);
    }
    if (result.owners_dropped)
        log_line(log, "[owner] %d more inventories hold Wood Logs; not listed",
                 result.owners_dropped);
    for (o = 0; o < result.orphan_count; ++o) {
        const struct hit* hit = &result.hits[result.orphans[o]];
        struct slot_ref slots[INV_SLOTS];
        int count;
        if (already_logged(state, hit->entity, UINT32_MAX - 1,
                           mix(UINT64_C(14695981039346656037), hit->bytes, INV_PAGE_SIZE)))
            continue;
        log_line(log, "[page] entity=%lu: no InventorySetup found that links this page",
                 (unsigned long)hit->entity);
        log_slots(log, hit->bytes);
        count = collect_slots(slots, 0, hit->entity, hit->bytes);
        log_count_verdict(log, "page", hit->entity, slots, count);
    }
    log_names(log, client, changed_owner);

    if (FaultGuardFaults() > MAX_FAULTS_TOTAL) {
        log_line(log, "[error] %ld lookups faulted in total; scanning stopped",
                 FaultGuardFaults());
        return -1;
    }
    if (result.inventory_type >= 0) return (int)PAGES_INTERVAL_MS;
    if (!result.pass_complete) return 0;
    if (!quiet) {
        if (result.pass_aligned_hits)
            log_line(log, "[scan] search pass %lu done: the Wood Logs id was found (see "
                          "[hit]) but no InventorySetup leads to those entities",
                     state->passes + 1);
        else
            log_line(log, "[scan] search pass %lu done: no inventory in any known registry "
                          "holds the Wood Logs id 0x%08lx; stand next to the chest that "
                          "has Wood Logs in it",
                     state->passes + 1, (unsigned long)WOOD_LOGS_ID);
    }
    ++state->passes;
    return (int)SEARCH_PAUSE_MS;
}

static DWORD WINAPI probe_thread(void* unused) {
    static struct report_state state;
    HANDLE log = open_log();
    uintptr_t logged_client = 0;
    LONG status_callbacks = 0;
    DWORD last_wait_log = 0, last_status = GetTickCount(), next_scan = GetTickCount();
    const char* last_wait_reason = NULL;
    const char* error;
    int first_callback_logged = 0, logged_registries = 0, scanning_stopped = 0;
    unsigned long scans = 0;
    (void)unused;
    if (log == INVALID_HANDLE_VALUE) return 1;
    state.logged_inventory_type = -1;
    state.inventory_type = -1;

    log_line(log, "Phase D inventory probe " PROBE_VERSION " (step 1, read only)");
    log_line(log, "Finds inventories holding Wood Logs and logs their slot bytes; "
                  "writes nothing to game data.");
    error = resolve_addresses(log);
    if (!error) error = install_hooks(log);
    if (error) {
        log_line(log, "[error] probe not started: %s", error);
        CloseHandle(log);
        return 1;
    }

    while (InterlockedCompareExchange(&stop_requested, 0, 0) == 0) {
        const LONG callbacks = InterlockedCompareExchange(&callback_count, 0, 0);
        const uintptr_t app = (uintptr_t)InterlockedCompareExchangePointer(
            &captured_app, NULL, NULL);
        const uintptr_t ui = (uintptr_t)InterlockedCompareExchangePointer(
            &captured_ui, NULL, NULL);
        const uintptr_t client = (uintptr_t)InterlockedCompareExchangePointer(
            &captured_client, NULL, NULL);
        const char* reason = (const char*)InterlockedCompareExchangePointer(
            &captured_reason, NULL, NULL);
        const DWORD now = GetTickCount();
        int registries = 0;
        LONG scanning;

        while (registries < MAX_REGISTRIES &&
               InterlockedCompareExchangePointer(&seen_registries[registries], NULL, NULL))
            ++registries;
        if (!callbacks) {
            reason = "hook is installed but UiCommandLoop has not been called yet";
        } else if (!first_callback_logged) {
            log_line(log, "[callback] first UiCommandLoop call seen");
            first_callback_logged = 1;
        }
        if (!reason && client && client != logged_client) {
            log_line(log, "[client] ready app=0x%llx ui(app+0x358e0)=0x%llx "
                          "client(ui+0x1b8)=0x%llx",
                     (unsigned long long)app, (unsigned long long)ui,
                     (unsigned long long)client);
            logged_client = client;
        }
        if (registries != logged_registries) {
            char list[400];
            size_t used = 0;
            int r;
            list[0] = '\0';
            for (r = 0; r < registries && used + 24 < sizeof(list); ++r)
                used += (size_t)snprintf(list + used, sizeof(list) - used, " 0x%llx",
                    (unsigned long long)(uintptr_t)InterlockedCompareExchangePointer(
                        &seen_registries[r], NULL, NULL));
            log_line(log, "[registry] %d seen through ViewInit:%s", registries, list);
            logged_registries = registries;
        }
        if (!reason && !client) reason = "client pointer was not captured";
        if (!reason && !registries)
            reason = "in the world, but no ECS registry seen through ViewInit yet";

        scanning = InterlockedCompareExchange(&scan_state, 0, 0);
        if (scanning == SCAN_DONE) {
            const int delay = report_scan(log, client, &state);
            ++scans;
            scanning_stopped = delay < 0;
            next_scan = GetTickCount() + (DWORD)(delay < 0 ? 0 : delay);
            InterlockedExchange(&scan_state, SCAN_IDLE);
        } else if (scanning == SCAN_IDLE && !reason && !scanning_stopped &&
                   (int)(now - next_scan) >= 0) {
            InterlockedExchange(&scan_state, SCAN_REQUESTED);
        }

        if (reason) {
            if (reason != last_wait_reason || now - last_wait_log >= STATUS_INTERVAL_MS) {
                log_line(log, "[wait] %s", reason);
                if (callbacks && !client)
                    log_line(log, "[chain] app=0x%llx ui(app+0x358e0)=0x%llx "
                                  "client(ui+0x1b8)=0x%llx",
                             (unsigned long long)app, (unsigned long long)ui,
                             (unsigned long long)client);
                last_wait_reason = reason;
                last_wait_log = now;
            }
        } else {
            last_wait_reason = NULL;
        }
        if (now - last_status >= STATUS_INTERVAL_MS) {
            log_line(log, "[live] callbacks=%lu (+%lu) viewinit calls=%lu registries=%d "
                          "scans=%lu inventory type=%d faults recovered=%ld",
                     (unsigned long)callbacks, (unsigned long)(callbacks - status_callbacks),
                     (unsigned long)InterlockedCompareExchange(&view_calls, 0, 0),
                     registries, scans, state.inventory_type, FaultGuardFaults());
            status_callbacks = callbacks;
            last_status = now;
        }
        Sleep(POLL_INTERVAL_MS);
    }
    CloseHandle(log);
    return 0;
}

__declspec(dllexport) const char* PhaseDInvProbeVersion(void) {
    return PROBE_VERSION;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE thread;
        own_module = module;
        DisableThreadLibraryCalls(module);
        thread = CreateThread(NULL, 0, probe_thread, NULL, 0, NULL);
        if (!thread) return FALSE;
        CloseHandle(thread);
    } else if (reason == DLL_PROCESS_DETACH) {
        InterlockedExchange(&stop_requested, 1);
    }
    return TRUE;
}
