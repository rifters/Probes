/* Simulated game for the step 2B diagnostic probe built with
   -DPHASE_D_TEST_HOST. It lays out a fake ItemInfoLookup (with the real
   1317040 prologue bytes, its call retargeted at a fake lookup helper), fake
   ItemInfo records carrying the debug-name BlobString and maxStack, and a
   fake UiCommandLoop, runs "frames", and checks the probe's log.
   The simulated game calls ItemInfoLookup from a worker thread: with a
   first ("menu") db before the client is ready, then with a second
   ("in-world") db after "client ready". The menu db returns NULL for every
   id; the in-world db returns the item records. That models the step 2B
   question: the probe must notice the db changed, replay the captured
   in-world pair from the UI thread, and run the four test lookups against
   the fresh in-world db.
   Usage: idprobe_host_test.exe <probe-test.dll> <clean|chained|null>
   - clean: no prior hook on ItemInfoLookup; all four items PASS, replay PASS.
   - chained: another mod's jump is already on ItemInfoLookup when the probe
     loads; the prior hook must still run and all four items PASS.
   - null: the Bronze Sword lookup returns NULL; three PASS, one FAIL. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/idprobe_host.h"

#define WOOD 0x2b0cf1d5u
#define STONE 0x25a43c2fu
#define SWORD 0x43108313u
#define BLOCK 0x81ae592du

typedef void (*LoopFn)(void*);
typedef uint8_t* (*LookupFn)(uint32_t, void*);

/* The real ItemInfoLookup prologue on build 1317040 (45 bytes, through the
   second ret). The E8 displacement at bytes 22-25 is patched at runtime to
   reach fake_lookup_helper. */
static const unsigned char lookup_prologue[46] = {
    0x89, 0x4c, 0x24, 0x08, 0x48, 0x83, 0xec, 0x28, 0x85, 0xc9, 0x74, 0x1b,
    0x48, 0x8d, 0x4a, 0x38, 0x48, 0x8d, 0x54, 0x24, 0x30, 0xe8, 0xd6, 0x22,
    0xff, 0xff, 0x48, 0x85, 0xc0, 0x74, 0x08, 0x48, 0x8b, 0x00, 0x48, 0x83,
    0xc4, 0x28, 0xc3, 0x33, 0xc0, 0x48, 0x83, 0xc4, 0x28, 0xc3
};

static unsigned char info_wood[0x900], info_stone[0x900], info_sword[0x900],
    info_block[0x900];
static int null_mode;
static unsigned prior_calls;

struct item_row {
    uint32_t id;
    unsigned char* info;
    const char* name;
    uint16_t max_stack;
};

static struct item_row table[4];

/* The db the game passes before the client is ready (menu/loading) and the
   db it passes once the world is loaded. The menu db holds nothing; the
   in-world db holds the items. */
static void* db_menu = (void*)0x12340000;
static void* db_world = (void*)0x56780000;
static volatile LONG in_world;   /* set when the client pointer appears */
static volatile LONG stop_worker;
static volatile LONG worker_paused; /* holds the worker still across the menu -> world switch */

static uint8_t* do_lookup(uint32_t itemId, void* itemDb) {
    int i;
    if (null_mode && itemId == SWORD) return NULL;
    if (itemDb == db_menu) return NULL; /* the menu db is empty */
    for (i = 0; i < 4; ++i)
        if (table[i].id == itemId) return table[i].info;
    return NULL;
}

/* Called by the fake ItemInfoLookup prologue: helper(db+0x38, &itemId) ->
   pointer to a slot holding the ItemInfo*, or to a NULL slot. The db
   arrives as db+0x38 (the prologue's lea), so recover it before the lookup:
   the menu db holds nothing, the in-world db holds the items. */
static uint8_t** fake_lookup_helper(void* db38, uint32_t* itemId) {
    static uint8_t* slot;
    void* itemDb = (void*)((uintptr_t)db38 - 0x38);
    slot = do_lookup(*itemId, itemDb);
    return &slot;
}

/* A prior hook left by "another mod": does the lookup itself. */
static uint8_t* prior_hook(uint32_t itemId, void* itemDb) {
    ++prior_calls;
    return do_lookup(itemId, itemDb);
}

static void jump_stub(unsigned char* at, void* destination) { /* mov rax, imm; jmp rax */
    at[0] = 0x48; at[1] = 0xb8;
    memcpy(at + 2, &destination, 8);
    at[10] = 0xff; at[11] = 0xe0;
}

/* Allocates executable memory near target (within rel32 range of it): the
   fake ItemInfoLookup calls the helper with an E8 rel32, so the code buffer
   must sit within +-2GB of the helper. A plain VirtualAlloc lands far away
   under Wine. Mirrors the probe's relay allocator. */
static unsigned char* alloc_near(uintptr_t target, SIZE_T size) {
    SYSTEM_INFO info;
    uintptr_t center, distance;
    GetSystemInfo(&info);
    if (!info.dwAllocationGranularity) return NULL;
    center = target - target % info.dwAllocationGranularity;
    for (distance = 0; distance < 0x70000000u;
         distance += info.dwAllocationGranularity) {
        uintptr_t candidates[2];
        unsigned int i;
        candidates[0] = center <= UINTPTR_MAX - distance ? center + distance : 0;
        candidates[1] = center >= distance ? center - distance : 0;
        for (i = 0; i < 2; ++i) {
            void* allocation;
            if (!candidates[i]) continue;
            allocation = VirtualAlloc((void*)candidates[i], size,
                                      MEM_RESERVE | MEM_COMMIT,
                                      PAGE_EXECUTE_READWRITE);
            if (allocation) return (unsigned char*)allocation;
        }
    }
    return NULL;
}

static void put16(unsigned char* base, size_t offset, uint16_t value) {
    memcpy(base + offset, &value, sizeof(value));
}

static void put32(unsigned char* base, size_t offset, uint32_t value) {
    memcpy(base + offset, &value, sizeof(value));
}

static void put64(unsigned char* base, size_t offset, uint64_t value) {
    memcpy(base + offset, &value, sizeof(value));
}

/* Builds one fake ItemInfo: maxStack at +0x14, debug-name BlobString at
   +0x820 (int32 rel + uint32 len, text at field+rel). */
static void build_info(unsigned char* info, const char* name, uint16_t max_stack) {
    const size_t len = strlen(name);
    memset(info, 0, 0x900);
    put16(info, 0x14, max_stack);
    put32(info, 0x820, 0x40); /* rel: text at field + 0x40 */
    put32(info, 0x824, (uint32_t)len);
    memcpy(info + 0x820 + 0x40, name, len);
}

static unsigned char* code;
static unsigned char* app;
static unsigned char* fake_lookup;

static void frame(void) {
    ((LoopFn)code)(app);
}

/* The HUD looks items up all the time, on its own thread: teach the probe
   the itemDb. Before the client is ready it passes the menu db; after, the
   in-world db. Runs on a different thread from the frames, so the probe's
   [thread] line must show the two threads differ. Paused across the
   menu -> world switch so no call ever happens with the menu db while the
   client is ready, or with the in-world db while it is not. */
static DWORD WINAPI worker_thread(void* unused) {
    (void)unused;
    while (!stop_worker) {
        if (!InterlockedCompareExchange(&worker_paused, 0, 0))
            ((LookupFn)fake_lookup)(WOOD,
                InterlockedCompareExchange(&in_world, 0, 0) ? db_world : db_menu);
        Sleep(1);
    }
    return 0;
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
    FILE* file = fopen("phase-d-idprobe-0.2.0.log", "rb");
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
    static struct IdProbeAddresses addresses;
    unsigned char *ui, *client;
    const char* mode;
    char value[32];
    const char* cursor;
    char* log;
    HANDLE worker = NULL;
    unsigned total_frames = 0;
    int32_t displacement;

    if (argc < 3) {
        printf("usage: %s <probe-test.dll> <clean|chained|null>\n", argv[0]);
        return 2;
    }
    mode = argv[2];
    null_mode = strcmp(mode, "null") == 0;
    if (strcmp(mode, "clean") && strcmp(mode, "chained") && strcmp(mode, "null")) {
        printf("unknown mode: %s\n", mode);
        return 2;
    }

    code = alloc_near((uintptr_t)&fake_lookup_helper, 4096);
    app = VirtualAlloc(NULL, 0x36000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ui = calloc(1, 0x200);
    client = calloc(1, 0x100);
    if (!code || !app || !ui || !client) return 2;

    build_info(info_wood, "Material_T1_Wood_Logs", 250);
    build_info(info_stone, "Build_TerrainMaterial_T1_Stone", 1000);
    build_info(info_sword, "Weapon_T1_1H_SwordEpic_01", 1);
    build_info(info_block, "Block_T1_Stone_Rough_CRAFTING", 5000);
    table[0].id = WOOD; table[0].info = info_wood;
    table[0].name = "Material_T1_Wood_Logs"; table[0].max_stack = 250;
    table[1].id = STONE; table[1].info = info_stone;
    table[1].name = "Build_TerrainMaterial_T1_Stone"; table[1].max_stack = 1000;
    table[2].id = SWORD; table[2].info = info_sword;
    table[2].name = "Weapon_T1_1H_SwordEpic_01"; table[2].max_stack = 1;
    table[3].id = BLOCK; table[3].info = info_block;
    table[3].name = "Block_T1_Stone_Rough_CRAFTING"; table[3].max_stack = 5000;

    /* Fake UiCommandLoop (real prologue bytes) and fake ItemInfoLookup. */
    memcpy(code, loop_code, sizeof(loop_code));
    fake_lookup = code + 0x100;
    memcpy(fake_lookup, lookup_prologue, sizeof(lookup_prologue));
    displacement = (int32_t)((uintptr_t)&fake_lookup_helper -
                             ((uintptr_t)fake_lookup + 26));
    if ((uintptr_t)((intptr_t)displacement + (uintptr_t)fake_lookup + 26) !=
        (uintptr_t)&fake_lookup_helper) {
        printf("fake helper is out of rel32 range from the fake lookup\n");
        return 2;
    }
    memcpy(fake_lookup + 22, &displacement, sizeof(displacement));
    FlushInstructionCache(GetCurrentProcess(), code, 4096);

    if (strcmp(mode, "chained") == 0)
        jump_stub(fake_lookup, (void*)&prior_hook);

    addresses.ui_loop = (uintptr_t)code;
    addresses.item_lookup = (uintptr_t)fake_lookup;

    put64(app, 0x358e0, (uint64_t)(uintptr_t)ui);

    snprintf(value, sizeof(value), "%llx", (unsigned long long)(uintptr_t)&addresses);
    SetEnvironmentVariableA("PHASE_D_TEST_HOST", value);
    DeleteFileA("phase-d-idprobe-0.2.0.log");
    worker = CreateThread(NULL, 0, worker_thread, NULL, 0, NULL);
    if (!worker) {
        printf("could not start the lookup worker thread\n");
        return 2;
    }
    if (!LoadLibraryA(argv[1])) {
        printf("could not load %s (%lu)\n", argv[1], GetLastError());
        return 2;
    }

    Sleep(400);                               /* hooks installed, no frames yet */
    total_frames += frames(400);              /* frames, but no client (menus) */
    InterlockedExchange(&worker_paused, 1);   /* hold lookups across the switch */
    Sleep(20);                                /* let any in-flight lookup finish */
    put64(ui, 0x1b8, (uint64_t)(uintptr_t)client);
    total_frames += frames(200);              /* let the UI hook capture the client */
    InterlockedExchange(&in_world, 1);        /* the game now passes the in-world db */
    InterlockedExchange(&worker_paused, 0);   /* resume lookups */
    total_frames += frames(2500);             /* in the world: db learned, lookups run */
    InterlockedExchange(&stop_worker, 1);
    WaitForSingleObject(worker, 5000);
    CloseHandle(worker);
    Sleep(300);                               /* let the probe thread log the results */

    log = read_log();
    if (!log) { printf("no log\n"); return 1; }
    puts(log);

    cursor = expect_after(log, "[test] simulated host build; not for use in the game");
    cursor = expect_after(cursor, "[entry] state=original prologue");
    cursor = expect_after(cursor, "[hook] installed at UiCommandLoop entry");
    if (strcmp(mode, "chained") == 0) {
        cursor = expect_after(cursor, "[lookup] ItemInfoLookup entry: existing hook "
                                      "(mov rax, imm64; jmp rax) leads to 0x");
        cursor = expect_after(cursor, "it stays in the chain");
    } else {
        cursor = expect_after(cursor, "[lookup] ItemInfoLookup entry: original prologue");
    }
    cursor = expect_after(cursor, "[lookup] ItemInfoLookup hook installed");
    cursor = expect_after(cursor, "[wait] hook is installed but UiCommandLoop has not "
                                  "been called yet");
    cursor = expect_after(cursor, "[callback] first UiCommandLoop call seen");
    cursor = expect_after(cursor, "[wait] UI+0x1b8 client pointer is null");
    cursor = expect_after(cursor, "[client] ready app=0x");
    /* [db] first is logged when the game first calls ItemInfoLookup, which
       is before the client is set; assert it unanchored. */
    expect_after(log, "[db] first itemDb: 0x12340000 (game call ");
    expect_after(log, ", client null)");
    cursor = expect_after(cursor, "[db] in-world itemDb: 0x56780000 (game call ");
    cursor = expect_after(cursor, ", client ready)");
    cursor = expect_after(cursor, "[dbset] distinct itemDb pointers seen: 2 "
                                  "(stored 2, beyond cap 0)");
    cursor = expect_after(cursor, "[dbset] 0x12340000 first seen at game call ");
    cursor = expect_after(cursor, ", client null");
    cursor = expect_after(cursor, "[dbset] 0x56780000 first seen at game call ");
    cursor = expect_after(cursor, ", client ready");
    cursor = expect_after(cursor, "[sample] id=0x2b0cf1d5 db=0x56780000 game "
                                  "returned non-NULL");
    cursor = expect_after(cursor, "[replay] id=0x2b0cf1d5 db=0x56780000 game "
                                  "returned 0x");
    cursor = expect_after(cursor, "; replay returned 0x");
    cursor = expect_after(cursor, " PASS (same pointer)");
    cursor = expect_after(cursor, "[thread] ui thread=");
    cursor = expect_after(cursor, "(different)");
    cursor = expect_after(cursor, "[item] 0x2b0cf1d5 Material_T1_Wood_Logs: info=0x");
    cursor = expect_after(cursor, "debug=\"Material_T1_Wood_Logs\" maxStack=250 "
                                  "catalog=250 PASS");
    cursor = expect_after(cursor, "[item] 0x25a43c2f Build_TerrainMaterial_T1_Stone: info=0x");
    cursor = expect_after(cursor, "debug=\"Build_TerrainMaterial_T1_Stone\" maxStack=1000 "
                                  "catalog=1000 PASS");
    if (null_mode) {
        cursor = expect_after(cursor, "[item] 0x43108313 Weapon_T1_1H_SwordEpic_01: "
                                      "ItemInfoLookup returned NULL FAIL");
    } else {
        cursor = expect_after(cursor, "[item] 0x43108313 Weapon_T1_1H_SwordEpic_01: info=0x");
        cursor = expect_after(cursor, "debug=\"Weapon_T1_1H_SwordEpic_01\" maxStack=1 "
                                      "catalog=1 PASS");
    }
    cursor = expect_after(cursor, "[item] 0x81ae592d Block_T1_Stone_Rough_CRAFTING: info=0x");
    cursor = expect_after(cursor, "debug=\"Block_T1_Stone_Rough_CRAFTING\" maxStack=5000 "
                                  "catalog=5000 PASS");
    if (null_mode)
        expect_after(cursor, "[result] 3 of 4 PASS - STOP");
    else
        expect_after(cursor, "[result] 4 of 4 PASS - the id bridge holds");
    expect_absent(log, "[error]");

    if (strcmp(mode, "chained") == 0) {
        if (!prior_calls) {
            printf("the other mod's hook never ran\n");
            ++failures;
        }
    } else if (prior_calls) {
        printf("the prior hook ran in %s mode\n", mode);
        ++failures;
    }
    if (!total_frames) { printf("no frames ran\n"); ++failures; }
    if (failures)
        printf("FAILED (%s)\n", mode);
    else
        printf("idprobe host test passed (%s, %u frames)\n", mode, total_frames);
    return failures ? 1 : 0;
}
