/* Simulated game for the step 1 probe built with -DPHASE_D_TEST_HOST. It lays
   out an ECS registry, inventories and a string store the way the probe expects,
   runs "frames", and checks the probe's log.
   Usage: invprobe_host_test.exe <probe-test.dll> */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/invprobe_host.h"

#define T_INVENTORY 283
#define T_SETUP 286
#define T_NAME 300
#define WOOD 0x2b0cf1d5u
#define STONE 0x11223344u
#define CAPACITY 2048

typedef void (*LoopFn)(void*);
typedef void (*ViewFn)(void*, void*, uint32_t);

struct component { uint16_t type; unsigned char* data; };
struct entity {
    uint32_t id;
    unsigned char record[0x20];
    uint64_t bits[10];
    struct component components[8];
    int count;
};

static struct entity entities[700];
static int entity_count;
static unsigned char registry[0x200], bogus_registry[0x200];
static uint64_t used_bits[CAPACITY / 64];
static uint32_t entity_ids[CAPACITY];
static void* entity_records[CAPACITY];
static unsigned char view_marker[8];
static unsigned view_calls, view_argument_errors, foreign_calls;
static volatile uintptr_t bad_address = 8;

static void put(unsigned char* base, size_t offset, uint64_t value) {
    memcpy(base + offset, &value, sizeof(value));
}

static struct entity* add_entity(uint32_t id) {
    struct entity* entity = &entities[entity_count];
    const int slot = entity_count * 2 + 1;
    void* bits = entity->bits;
    entity->id = id;
    memcpy(entity->record + 0x18, &bits, sizeof(bits));
    used_bits[slot >> 6] |= UINT64_C(1) << (slot & 63);
    entity_ids[slot] = id;
    entity_records[slot] = entity->record;
    ++entity_count;
    return entity;
}

static unsigned char* add_component(struct entity* entity, uint16_t type,
                                    unsigned char* data) {
    if (!data) data = calloc(1, 128);
    entity->components[entity->count].type = type;
    entity->components[entity->count].data = data;
    ++entity->count;
    entity->bits[type >> 6] |= UINT64_C(1) << (type & 63);
    return data;
}

static void put_slot(unsigned char* page, int slot, uint32_t id, uint32_t count,
                     uint32_t pide) {
    const uint32_t values[3] = {id, count, pide};
    memcpy(page + slot * 12, values, sizeof(values));
}

static struct entity* find_entity(uint32_t id) {
    int i;
    for (i = 0; i < entity_count; ++i)
        if (entities[i].id == id) return &entities[i];
    return NULL;
}

/* GetEntityComponent(out16, registry, &type, entity) */
static void** fake_get_component(void** out, void* reg, void* accessor, uint32_t id) {
    const uint16_t type = *(const uint16_t*)accessor;
    struct entity* entity = reg == registry ? find_entity(id) : NULL;
    int i;
    out[0] = NULL;
    out[1] = NULL;
    if (id == 4003 && type == 80) /* a lookup that crashes inside the game */
        out[0] = (void*)*(volatile uintptr_t*)bad_address;
    for (i = 0; entity && i < entity->count; ++i)
        if (entity->components[i].type == type) out[0] = entity->components[i].data;
    return out;
}

/* GetEntity(iter, entity) */
static void* fake_get_entity(void** iter, uint32_t id) {
    void* reg;
    struct entity* entity;
    memcpy(&reg, (unsigned char*)iter[0] + 0x30, sizeof(reg));
    entity = reg == registry ? find_entity(id) : NULL;
    return entity ? entity->record : NULL;
}

static void fake_view_init(void* iter, void* view, uint32_t size) {
    (void)iter;
    ++view_calls;
    if (view != view_marker || size != 0x60) ++view_argument_errors;
}

static void foreign_view_hook(void* iter, void* view, uint32_t size) {
    ++foreign_calls;
    fake_view_init(iter, view, size);
}

static void jump_stub(unsigned char* at, void* destination) { /* mov rax, imm; jmp rax */
    at[0] = 0x48; at[1] = 0xb8;
    memcpy(at + 2, &destination, 8);
    at[10] = 0xff; at[11] = 0xe0;
}

/* sub rsp,28; call target; add rsp,28; ret. Returns the address of the call. */
static uintptr_t call_stub(unsigned char* at, unsigned char* target) {
    static const unsigned char head[] = {0x48, 0x83, 0xec, 0x28};
    static const unsigned char tail[] = {0x48, 0x83, 0xc4, 0x28, 0xc3};
    unsigned char* call = at + sizeof(head);
    const int32_t displacement = (int32_t)(target - (call + 5));
    memcpy(at, head, sizeof(head));
    call[0] = 0xe8;
    memcpy(call + 1, &displacement, 4);
    memcpy(call + 5, tail, sizeof(tail));
    return (uintptr_t)call;
}

static unsigned char* code;
static unsigned char* app;
static unsigned char main_description[0x40], bogus_description[0x40];

static void frame(void) {
    void* iter[2] = {NULL, NULL};
    int i;
    ((LoopFn)code)(app);
    iter[0] = bogus_description; /* a registry whose table cannot be right */
    ((ViewFn)(code + 0x100 + 0x40 * 5))(iter, view_marker, 0x60);
    iter[0] = main_description;
    for (i = 0; i < 5; ++i) ((ViewFn)(code + 0x100 + 0x40 * i))(iter, view_marker, 0x60);
    iter[0] = NULL; /* an iterator without a description must be ignored */
    ((ViewFn)(code + 0x100))(iter, view_marker, 0x60);
}

static unsigned frames(unsigned milliseconds) {
    const DWORD end = GetTickCount() + milliseconds;
    unsigned count = 0;
    while ((int)(end - GetTickCount()) > 0) {
        frame();
        ++count;
        Sleep(5);
    }
    return count;
}

static char* read_log(void) {
    static char text[1 << 20];
    FILE* file = fopen("phase-d-invprobe.log", "rb");
    size_t size;
    if (!file) return NULL;
    size = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[size] = '\0';
    return text;
}

static int failures;
static const char* expect_after(const char* from, const char* needle) {
    const char* found = from ? strstr(from, needle) : NULL;
    if (!found) {
        printf("MISSING (or out of order): %s\n", needle);
        ++failures;
        return from;
    }
    return found;
}
static void expect_absent(const char* log, const char* needle) {
    if (strstr(log, needle)) {
        printf("UNEXPECTED: %s\n", needle);
        ++failures;
    }
}

int main(int argc, char** argv) {
    static const unsigned char loop_code[] = {
        0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
        0x48,0x89,0xc8,0x41,0x5f,0x41,0x5e,0x41,0x5d,0x41,0x5c,
        0x5f,0x5e,0x5b,0x5d,0xc3
    };
    static struct InvProbeAddresses addresses;
    static uint64_t store_used, store_keys[8], store_entries[8];
    static const char chest_name[] = "PC NAME PROBE 2";
    unsigned char *ui, *client, *store, *name_entry, *edge, *chest_page, *data;
    struct entity* entity;
    uint32_t links[16];
    char value[32];
    const char* cursor;
    char* log;
    unsigned total_frames = 0;
    int i;

    if (argc < 2) return 2;
    code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    app = VirtualAlloc(NULL, 0x36000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    edge = VirtualAlloc(NULL, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ui = calloc(1, 0x200);
    client = calloc(1, 0x100);
    store = calloc(1, 0x200);
    name_entry = calloc(1, 0x28);
    if (!code || !app || !edge || !ui || !client || !store || !name_entry) return 2;
    if (!VirtualFree(edge + 4096, 4096, MEM_DECOMMIT)) return 2; /* nothing after page 1 */

    memcpy(code, loop_code, sizeof(loop_code));
    jump_stub(code + 0x40, (void*)&fake_view_init);
    jump_stub(code + 0x60, (void*)&foreign_view_hook);
    for (i = 0; i < 6; ++i) /* site 3 was already redirected by "another mod" */
        addresses.view_sites[i] =
            call_stub(code + 0x100 + 0x40 * i, code + (i == 3 ? 0x60 : 0x40));
    FlushInstructionCache(GetCurrentProcess(), code, 4096);
    addresses.ui_loop = (uintptr_t)code;
    addresses.view_init = (uintptr_t)(code + 0x40);
    addresses.get_component = (uintptr_t)&fake_get_component;
    addresses.get_entity = (uintptr_t)&fake_get_entity;

    /* ECS registry */
    put(registry, 0x150, (uint64_t)(uintptr_t)used_bits);
    put(registry, 0x158, CAPACITY);
    put(registry, 0x170, (uint64_t)(uintptr_t)entity_ids);
    put(registry, 0x188, (uint64_t)(uintptr_t)entity_records);
    put(main_description, 0x30, (uint64_t)(uintptr_t)registry);
    put(bogus_registry, 0x158, UINT64_C(0x10000000));
    put(bogus_description, 0x30, (uint64_t)(uintptr_t)bogus_registry);

    /* decoys first: the id inside components that are not inventories */
    data = add_component(add_entity(4000), 50, NULL);
    put(data, 8, WOOD);                      /* not on a slot boundary */
    data = add_component(add_entity(4001), 60, NULL);
    put(data, 0, WOOD);                      /* slot-aligned, but nothing links it */
    data = edge + 4096 - 12;                 /* 12-byte component at the end of a page */
    put(data, 4, (uint64_t)WOOD << 32);
    add_component(add_entity(4002), 70, data);
    add_component(add_entity(4003), 80, NULL); /* its lookup faults */
    for (i = 0; i < 150; ++i) {
        entity = add_entity(10000 + (uint32_t)i);
        add_component(entity, 12, NULL);
        add_component(entity, 133, NULL);
        add_component(entity, (uint16_t)(400 + i % 100), NULL);
    }
    /* the scratch chest: 7 Wood Logs and 3 Stone on its own page, two empty pages */
    entity = add_entity(1500);
    add_component(entity, 12, NULL);
    chest_page = add_component(entity, T_INVENTORY, NULL);
    put_slot(chest_page, 0, WOOD, 7, 0);
    put_slot(chest_page, 1, STONE, 3, 0);
    memset(links, 0, sizeof(links));
    links[0] = 1500; links[1] = 3001; links[2] = 3002;
    data = add_component(entity, T_SETUP, NULL);
    memcpy(data, links, sizeof(links));
    data[0x40] = 4; data[0x41] = 4; data[0x42] = 4;
    data[0x53] = 1;
    put(add_component(entity, T_NAME, NULL), 0, 777);
    add_component(add_entity(3001), T_INVENTORY, NULL);
    add_component(add_entity(3002), T_INVENTORY, NULL);
    for (i = 0; i < 100; ++i) add_component(add_entity(20000 + (uint32_t)i), 133, NULL);
    /* the player carries 40 Wood Logs on a backpack page */
    entity = add_entity(5);
    add_component(entity, T_INVENTORY, NULL);
    memset(links, 0xff, sizeof(links)); /* unused links stored as 0xffffffff */
    links[0] = 5; links[1] = 2001;
    data = add_component(entity, T_SETUP, NULL);
    memcpy(data, links, sizeof(links));
    data[0x40] = 2; data[0x41] = 4;
    data = add_component(add_entity(2001), T_INVENTORY, NULL);
    put_slot(data, 5, WOOD, 40, 0);

    /* app -> ui -> client -> custom string store */
    put(name_entry, 0x18, (uint64_t)(uintptr_t)chest_name);
    put(name_entry, 0x20, sizeof(chest_name) - 1);
    store_keys[2] = 777;
    store_entries[2] = (uint64_t)(uintptr_t)name_entry;
    store_used = 1u << 2;
    put(store, 0x198, (uint64_t)(uintptr_t)&store_used);
    put(store, 0x1a0, 8);
    put(store, 0x1b8, (uint64_t)(uintptr_t)store_keys);
    put(store, 0x1d0, (uint64_t)(uintptr_t)store_entries);
    put(client, 0xf0, (uint64_t)(uintptr_t)store);
    put(app, 0x358e0, (uint64_t)(uintptr_t)ui);

    snprintf(value, sizeof(value), "%llx", (unsigned long long)(uintptr_t)&addresses);
    SetEnvironmentVariableA("PHASE_D_TEST_HOST", value);
    DeleteFileA("phase-d-invprobe.log");
    if (!LoadLibraryA(argv[1])) {
        printf("could not load %s (%lu)\n", argv[1], GetLastError());
        return 2;
    }

    Sleep(400);                               /* hooks installed, no frames yet */
    total_frames += frames(400);              /* frames, but no client (menus) */
    put(ui, 0x1b8, (uint64_t)(uintptr_t)client);
    total_frames += frames(2500);             /* in the world: search, then pages */
    put_slot(chest_page, 0, WOOD, 9, 0);      /* the chest's contents change */
    put_slot(chest_page, 1, STONE, 5, 0);
    total_frames += frames(1200);

    log = read_log();
    if (!log) { printf("no log\n"); return 1; }
    puts(log);

    cursor = expect_after(log, "[viewinit] client_cursor: redirected");
    cursor = expect_after(cursor, "[viewinit] setup_actionbar: redirected; the redirect "
                                  "another mod put there");
    cursor = expect_after(cursor, "[viewinit] 6 of 6 calls redirected");
    cursor = expect_after(cursor, "[entry] state=original prologue");
    cursor = expect_after(cursor, "[hook] installed at UiCommandLoop entry");
    cursor = expect_after(cursor, "[wait] hook is installed but UiCommandLoop has not "
                                  "been called yet");
    cursor = expect_after(cursor, "[callback] first UiCommandLoop call seen");
    cursor = expect_after(cursor, "[wait] UI+0x1b8 client pointer is null");
    cursor = expect_after(cursor, "[client] ready app=0x");
    cursor = expect_after(cursor, "skipped: registry+0x158 entity capacity is above");
    cursor = expect_after(cursor, "[inventory] component type 283 is the Inventory and "
                                  "type 286 the InventorySetup");
    cursor = expect_after(cursor, "[owner] entity=1500 InventorySetup component type=286 "
                                  "links (entity:category): 1500:cat4 3001:cat4 3002:cat4");
    cursor = expect_after(cursor, "[page] owner=1500 page entity=1500 category=4");
    cursor = expect_after(cursor, "[slot]   0 at +0x00: D5 F1 0C 2B 07 00 00 00 00 00 00 00"
                                  "   u32: 0x2b0cf1d5 7 0   <- Wood Logs id");
    cursor = expect_after(cursor, "[slot]   1 at +0x0c: 44 33 22 11 03 00 00 00 00 00 00 00"
                                  "   u32: 0x11223344 3 0");
    cursor = expect_after(cursor, "[page] owner=1500 page entity=3001 category=4: all 8 "
                                  "slots zero");
    cursor = expect_after(cursor, "[count] owner=1500: the Wood Logs slot (page 1500 slot 0) "
                                  "holds 7 and page 1500 slot 1 (item id 0x11223344) holds 3 "
                                  "at slot offset +4 (4-byte)");
    cursor = expect_after(cursor, "[count] RESULT owner=1500: the count is the u32 at slot "
                                  "offset +4");
    cursor = expect_after(cursor, "[name] owner=1500 component type=300 string id=777 "
                                  "text=PC NAME PROBE 2");
    /* after the contents changed, the chest is dumped again without a 7-and-3 result */
    cursor = expect_after(cursor, "[slot]   0 at +0x00: D5 F1 0C 2B 09 00 00 00 00 00 00 00");
    cursor = expect_after(cursor, "[count] owner=1500: 1 Wood Logs slot(s), but no slot "
                                  "offset holds 7");
    expect_after(log, "[registry] 2 seen through ViewInit:");
    expect_after(log, "entity=4000 component type=50");
    expect_after(log, "Wood Logs id at +0x08 (not on a 12-byte slot boundary)");
    expect_after(log, "entity=4001 component type=60");
    expect_after(log, "entity=4002 component type=70");
    expect_after(log, "faulted=1");
    expect_after(log, "[owner] entity=5 (player) InventorySetup component type=286 links "
                      "(entity:category): 5:cat2 2001:cat4");
    expect_after(log, "[slot]   5 at +0x3c: D5 F1 0C 2B 28 00 00 00 00 00 00 00");
    expect_after(log, "[count] owner=5: 1 Wood Logs slot(s), but no slot offset holds 7");
    expect_after(log, "[name] owner=5: none of its");
    expect_after(log, "[live] callbacks=");
    expect_absent(log, "[error]");
    expect_absent(log, "RESULT owner=5");
    expect_absent(log, "owner=4001");

    if (view_argument_errors) { printf("ViewInit arguments were changed\n"); ++failures; }
    if (view_calls != total_frames * 7) {
        printf("ViewInit ran %u times for %u frames\n", view_calls, total_frames);
        ++failures;
    }
    if (foreign_calls != total_frames) {
        printf("the other mod's redirect ran %u times for %u frames\n", foreign_calls,
               total_frames);
        ++failures;
    }
    printf(failures ? "FAILED\n" : "invprobe host test passed (%u frames)\n", total_frames);
    return failures ? 1 : 0;
}
