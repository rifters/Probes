/* Phase D step 2B diagnostic probe: why did ItemInfoLookup return NULL in
   step 2? It tracks every distinct itemDb pointer the game itself passes
   (first-learned vs in-world), captures one whole live game call and replays
   that exact (itemId, itemDb) pair from the UI thread, samples the game's own
   lookups, and re-runs the four test lookups with the fresh in-world db. It
   reads game memory and calls one game lookup function; it never writes game
   data. */
#include <windows.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "client_chain.h"
#include "code_memory.h"
#include "direct_hook.h"
#include "entry_guard.h"
#include "fault_guard.h"
#include "idprobe_host.h"
#include "MinHook.h"

#define PROBE_VERSION "0.2.0"
#define EXPECTED_GAME_TIMESTAMP 1796228141u
#define EXPECTED_IMAGE_SIZE 44544000u
#define ITEM_LOOKUP_RVA 0x00eb4fc0u
#define UI_LOOP_RVA 0x00856b60u
#define ITEM_DEBUG_NAME_OFFSET 0x820u
#define ITEM_MAX_STACK_OFFSET 0x14u
#define MAX_DEBUG_NAME 512u
#define MAX_DEBUG_LEN 400u /* QD BlobText rejects longer names */
#define DB_SET_CAP 8u      /* distinct itemDb pointers tracked */
#define SAMPLE_CAP 8u      /* distinct in-world itemIds sampled */
#define RAL_MAX_STACK 65535u /* RAL raises max stacks to 65k; the debug-name
                                match is the decisive check, not the stack */

#define POLL_INTERVAL_MS 250u
#define STATUS_INTERVAL_MS 10000u

/* ItemInfoLookup(itemId, itemDb) -> ItemInfo, or NULL. QD inventory.cpp:40. */
typedef uint8_t* (*ItemInfoLookupFn)(uint32_t itemId, void* itemDb);
typedef void (*UiCommandLoopFn)(void*);

struct test_item {
    uint32_t id;
    const char* catalog_name;
    uint16_t catalog_max_stack;
};

static const struct test_item test_items[] = {
    {0x2b0cf1d5u, "Material_T1_Wood_Logs", 250},
    {0x25a43c2f, "Build_TerrainMaterial_T1_Stone", 1000},
    {0x43108313u, "Weapon_T1_1H_SwordEpic_01", 1},
    {0x81ae592du, "Block_T1_Stone_Rough_CRAFTING", 5000}
};
#define TEST_ITEM_COUNT (sizeof(test_items) / sizeof(test_items[0]))

struct item_result {
    int called;
    int faulted;
    uintptr_t info;
    char debug_name[MAX_DEBUG_NAME];
    uint32_t debug_len;
    int name_ok;
    uint16_t max_stack;
    int stack_ok;
    int ral_stack; /* name matches but maxStack is 65535: likely RAL, still a pass */
    int pass;
    const char* fail;
};

static HMODULE own_module;
static struct IdProbeAddresses addresses;
static PVOID volatile original_ui_command_loop;
static PVOID volatile original_item_lookup; /* MinHook trampoline */
static PVOID volatile learned_item_db;
static volatile LONG lookup_calls; /* game calls seen through the detour */
static volatile LONG lookups_started;
static volatile LONG lookups_done;
static struct item_result results[TEST_ITEM_COUNT];
static volatile LONG callback_count;
static PVOID volatile captured_app;
static PVOID volatile captured_ui;
static PVOID volatile captured_client;
static PVOID volatile captured_reason;
static volatile LONG stop_requested;

/* ---- Step 2B diagnostics: what db the game passes, and what its own calls
   return. Written by the detour on any game thread, read by the UI thread
   (run_lookups) and the probe thread (logging). The detour stays minimal:
   atomic stores only, no logging, no allocation, no guarded calls. -------- */

/* Every distinct itemDb the game itself passes, with the game call number it
   was first seen at and whether the client pointer was ready then. Cap 8;
   further distinct pointers are counted, not stored. A racing duplicate
   entry is harmless and is deduped when the set is logged. */
struct db_entry {
    PVOID db;
    LONG first_call;
    LONG client_ready;
};
static struct db_entry db_set[DB_SET_CAP];
static volatile LONG db_set_extra;

/* First-learned db (what step 2 used) and its metadata. */
static volatile LONG learned_first_call;
static volatile LONG learned_client_ready;

/* Latest in-world db: most recent non-null db from a game call that arrived
   while the client pointer was ready. The test lookups use this, not the
   first-learned db. */
static PVOID volatile in_world_item_db;
static volatile LONG in_world_call;

/* One whole live game call: the most recent in-world call that returned
   non-NULL. Guarded by a seqlock: capture_seq is odd while the detour is
   writing the record, even when it is stable. Readers retry until the
   sequence is even and unchanged across the read. */
static volatile LONG capture_seq;
static uint32_t capture_item_id;
static PVOID capture_item_db;
static PVOID capture_result;
static LONG capture_thread;
static LONG capture_call_no;
static volatile LONG capture_valid;

/* First few distinct itemIds the game looks up while in-world, with the db
   it passed and whether the game got a non-NULL result back. The id store
   publishes the entry (it is written last); readers skip id == 0. */
struct sample_entry {
    uint32_t id;
    PVOID db;
    LONG non_null;
    LONG call_no;
};
static struct sample_entry samples[SAMPLE_CAP];
static volatile LONG sample_count;

/* The replay: the exact (itemId, itemDb) pair from the captured live call,
   called again from the UI thread. Filled by run_lookups, logged by the
   probe thread. */
struct replay_result {
    int called;
    int faulted;
    uintptr_t info;
    uintptr_t game_result;
    uint32_t id;
    PVOID db;
    LONG game_thread;
    LONG ui_thread;
    int pass;
};
static struct replay_result replay;

/* ---- logging ---------------------------------------------------------- */

static void append_log(HANDLE file, const char* text) {
    DWORD written = 0;
    const DWORD size = (DWORD)strlen(text);
    if (!WriteFile(file, text, size, &written, NULL) || written != size)
        OutputDebugStringA("Phase D id probe: log write failed\n");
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
    wcscpy(path + length, L"phase-d-idprobe-0.2.0.log");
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

/* ---- guarded reads (game UI thread) ----------------------------------- */

static uintptr_t guarded_copy(uintptr_t destination, uintptr_t source,
                              uintptr_t length, uintptr_t unused) {
    (void)unused;
    memcpy((void*)destination, (const void*)source, (size_t)length);
    return 1;
}

static int ui_thread_read(uintptr_t address, void* output, size_t length) {
    uintptr_t ignored;
    if (!address) return 0;
    return FaultGuardCall4((uintptr_t)&guarded_copy, (uintptr_t)output, address,
                           length, 0, &ignored) != 0;
}

/* ---- ItemInfoLookup entry classification ------------------------------ */

/* QD inventory.cpp:493 pattern for the original prologue, 31 bytes with the
   two jump displacements wildcarded:
   89 4C 24 08 48 83 EC 28 85 C9 74 ?? 48 8D 4A 38 48 8D 54 24 30
   E8 ?? ?? ?? ?? 48 85 C0 74 ?? */
static int item_lookup_entry_is_original(const unsigned char* bytes, size_t length) {
    static const unsigned char first[] = {
        0x89, 0x4c, 0x24, 0x08, 0x48, 0x83, 0xec, 0x28, 0x85, 0xc9, 0x74
    };
    static const unsigned char second[] = {
        0x48, 0x8d, 0x4a, 0x38, 0x48, 0x8d, 0x54, 0x24, 0x30, 0xe8
    };
    static const unsigned char third[] = {0x48, 0x85, 0xc0, 0x74};
    if (length < 31) return 0;
    return memcmp(bytes, first, sizeof(first)) == 0 &&
           memcmp(bytes + 12, second, sizeof(second)) == 0 &&
           memcmp(bytes + 26, third, sizeof(third)) == 0;
}

struct ItemLookupHookInfo {
    enum UiEntryKind kind;
    uintptr_t existing_destination;
    unsigned char before[32];
    unsigned char after[32];
};

/* Hooks ItemInfoLookup's entry with MinHook. An existing jump left by another
   mod is kept in the chain: the trampoline continues through that mod.
   Unknown entry bytes are never overwritten. MinHook must already be
   initialized (the UiCommandLoop hook does that); a second initialize is
   tolerated. Returns NULL on success, else a static reason. */
static const char* install_item_lookup_hook(void* target, void* detour,
                                            PVOID volatile* original,
                                            struct ItemLookupHookInfo* info) {
    const uintptr_t address = (uintptr_t)target;
    unsigned char recheck[32];
    void* trampoline = NULL;
    const char* error = NULL;
    MH_STATUS status;

    memset(info, 0, sizeof(*info));
    if (!CodeCopy(address, info->before, sizeof(info->before)))
        return "ItemInfoLookup entry unreadable";
    if (item_lookup_entry_is_original(info->before, sizeof(info->before))) {
        info->kind = UI_ENTRY_ORIGINAL;
    } else {
        info->kind = DecodeUiEntry(info->before, sizeof(info->before), address,
                                   &info->existing_destination);
        if (info->kind == UI_ENTRY_UNKNOWN)
            return "ItemInfoLookup entry bytes are not recognized; not overwriting them";
        if ((info->existing_destination >= address &&
             info->existing_destination < address + sizeof(info->before)) ||
            !CodeIsExecutable(info->existing_destination))
            return "existing ItemInfoLookup hook leads to a non-executable address";
    }

    status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED)
        return MH_StatusToString(status);
    status = MH_CreateHook(target, detour, &trampoline);
    if (status != MH_OK) {
        error = MH_StatusToString(status);
        goto fail;
    }
    if (!CodeCopy(address, recheck, sizeof(recheck)) ||
        memcmp(info->before, recheck, sizeof(recheck)) != 0) {
        error = "ItemInfoLookup entry changed while preparing the hook";
        goto fail;
    }
    InterlockedExchangePointer(original, trampoline);
    status = MH_EnableHook(target);
    if (status != MH_OK) {
        error = MH_StatusToString(status);
        goto fail;
    }
    if (!CodeCopy(address, info->after, sizeof(info->after)))
        memset(info->after, 0, sizeof(info->after));
    return NULL;

fail:
    InterlockedExchangePointer(original, NULL);
    return error;
}

/* ---- ItemInfoLookup detour (any game thread) -------------------------- */

/* Record one distinct itemDb pointer in the bounded set, with the game call
   number and client state at first sight. */
static void db_set_note(void* itemDb, LONG call_no, int client_ready) {
    LONG i;
    for (i = 0; i < (LONG)DB_SET_CAP; ++i) {
        PVOID seen = InterlockedCompareExchangePointer(&db_set[i].db, NULL, NULL);
        if (seen == itemDb) return;
        if (!seen) {
            if (InterlockedCompareExchangePointer(&db_set[i].db, itemDb, NULL) == NULL) {
                InterlockedExchange(&db_set[i].first_call, call_no);
                InterlockedExchange(&db_set[i].client_ready, client_ready);
                return;
            }
            i = -1; /* lost the race for this slot; rescan from the top */
        }
    }
    InterlockedIncrement(&db_set_extra);
}

/* Record the most recent in-world game call that returned non-NULL, whole:
   (itemId, itemDb, returned pointer, thread id). Seqlock write. */
static void capture_note(uint32_t itemId, void* itemDb, uint8_t* result,
                         LONG call_no) {
    InterlockedIncrement(&capture_seq); /* odd: writing */
    capture_item_id = itemId;
    capture_item_db = itemDb;
    capture_result = result;
    capture_thread = GetCurrentThreadId();
    capture_call_no = call_no;
    InterlockedIncrement(&capture_seq); /* even: stable */
    InterlockedExchange(&capture_valid, 1);
}

/* Record one distinct in-world itemId the game looked up, with the db it
   passed and whether the game got a non-NULL result back. */
static void sample_note(uint32_t itemId, void* itemDb, int non_null,
                        LONG call_no) {
    LONG i, count = InterlockedCompareExchange(&sample_count, 0, 0);
    LONG slot;
    for (i = 0; i < count && i < (LONG)SAMPLE_CAP; ++i) {
        if (samples[i].id == itemId) return;
    }
    slot = InterlockedIncrement(&sample_count) - 1;
    if (slot < 0 || slot >= (LONG)SAMPLE_CAP) return;
    samples[slot].db = itemDb;
    samples[slot].non_null = non_null;
    samples[slot].call_no = call_no;
    InterlockedExchange((LONG volatile*)&samples[slot].id, (LONG)itemId);
}

/* Minimal: track what the game passes and returns, then call the original.
   No logging, no allocation, no guarded calls in here. */
static uint8_t* item_lookup_detour(uint32_t itemId, void* itemDb) {
    const ItemInfoLookupFn next =
        (ItemInfoLookupFn)InterlockedCompareExchangePointer(
            &original_item_lookup, NULL, NULL);
    const LONG call_no = InterlockedIncrement(&lookup_calls);
    const int client_ready =
        InterlockedCompareExchangePointer(&captured_client, NULL, NULL) != NULL;
    uint8_t* result;
    if (itemDb) {
        /* First-learned db (what step 2 used), with its metadata. */
        if (InterlockedCompareExchangePointer(&learned_item_db, itemDb, NULL) == NULL) {
            InterlockedExchange(&learned_first_call, call_no);
            InterlockedExchange(&learned_client_ready, client_ready);
        }
        db_set_note(itemDb, call_no, client_ready);
        if (client_ready) {
            InterlockedExchangePointer(&in_world_item_db, itemDb);
            InterlockedExchange(&in_world_call, call_no);
        }
    }
    result = next(itemId, itemDb);
    if (client_ready && itemDb) {
        if (result) capture_note(itemId, itemDb, result, call_no);
        sample_note(itemId, itemDb, result != NULL, call_no);
    }
    return result;
}

/* ---- reading an ItemInfo record (game UI thread) ----------------------- */

/* BlobString at info+0x820: int32 offset relative to the field, uint32 length.
   QD BlobText (inventory.cpp:1035): text = field + rel. */
static int read_debug_name(uintptr_t info, char* output, size_t output_size,
                           uint32_t* length_out) {
    unsigned char field[8];
    int32_t rel;
    uint32_t length;
    uintptr_t text_address;
    size_t i;
    if (!ui_thread_read(info + ITEM_DEBUG_NAME_OFFSET, field, sizeof(field)))
        return 0;
    memcpy(&rel, field, sizeof(rel));
    memcpy(&length, field + 4, sizeof(length));
    if (!rel || !length || length >= output_size || length > MAX_DEBUG_LEN)
        return 0;
    text_address = info + ITEM_DEBUG_NAME_OFFSET + (uintptr_t)(intptr_t)rel;
    if (!ui_thread_read(text_address, output, length)) return 0;
    for (i = 0; i < length; ++i)
        if ((unsigned char)output[i] < 0x20 || (unsigned char)output[i] > 0x7e)
            return 0;
    output[length] = '\0';
    *length_out = length;
    return 1;
}

static int read_max_stack(uintptr_t info, uint16_t* value) {
    unsigned char bytes[2];
    if (!ui_thread_read(info + ITEM_MAX_STACK_OFFSET, bytes, sizeof(bytes)))
        return 0;
    memcpy(value, bytes, sizeof(*value));
    return 1;
}

/* Read the captured live-call record under the seqlock. Returns 1 with the
   fields filled, or 0 if no stable read appeared within 100 attempts. */
static int copy_capture(uint32_t* item_id, PVOID* item_db, PVOID* result,
                        LONG* thread_id, LONG* call_no) {
    int attempt;
    for (attempt = 0; attempt < 100; ++attempt) {
        LONG seq_before = InterlockedCompareExchange(&capture_seq, 0, 0);
        uint32_t id;
        PVOID db, res;
        LONG tid, cno;
        LONG seq_after;
        if (seq_before & 1) {
            Sleep(0);
            continue;
        }
        id = capture_item_id;
        db = capture_item_db;
        res = capture_result;
        tid = capture_thread;
        cno = capture_call_no;
        seq_after = InterlockedCompareExchange(&capture_seq, 0, 0);
        if (seq_before == seq_after) {
            *item_id = id;
            *item_db = db;
            *result = res;
            *thread_id = tid;
            *call_no = cno;
            return 1;
        }
    }
    return 0;
}

/* Runs once, on the UI thread, after the client is ready AND at least one
   in-world game call has been captured. First replays the exact
   (itemId, itemDb) pair from that live call, then calls the original
   ItemInfoLookup (through the trampoline, so a chained mod stays in the
   chain) for each test item against the fresh in-world db and records the
   outcome. Fills replay and results[] and sets lookups_done; the probe
   thread does the logging. */
static void run_lookups(void) {
    const ItemInfoLookupFn original =
        (ItemInfoLookupFn)InterlockedCompareExchangePointer(
            &original_item_lookup, NULL, NULL);
    void* item_db =
        InterlockedCompareExchangePointer(&in_world_item_db, NULL, NULL);
    size_t i;
    if (!original || !item_db) return;

    /* 1. Replay the exact pair from a live game call. A non-NULL return
       means the UI-thread call path works for the pair the game itself
       used; a NULL return with a non-NULL game result means call context. */
    memset(&replay, 0, sizeof(replay));
    replay.ui_thread = (LONG)GetCurrentThreadId();
    {
        uint32_t replay_id = 0;
        PVOID replay_db = NULL, replay_game_result = NULL;
        LONG replay_game_thread = 0, replay_call_no = 0;
        if (copy_capture(&replay_id, &replay_db, &replay_game_result,
                         &replay_game_thread, &replay_call_no)) {
            uintptr_t info = 0;
            replay.called = 1;
            replay.id = replay_id;
            replay.db = replay_db;
            replay.game_result = (uintptr_t)replay_game_result;
            replay.game_thread = replay_game_thread;
            if (!FaultGuardCall4((uintptr_t)original, replay_id,
                                 (uintptr_t)replay_db, 0, 0, &info)) {
                replay.faulted = 1;
            } else {
                replay.info = info;
                replay.pass = info != 0;
            }
        }
    }

    /* 2. The four test lookups, with the fresh in-world db. */
    for (i = 0; i < TEST_ITEM_COUNT; ++i) {
        struct item_result* result = &results[i];
        uintptr_t info = 0;
        memset(result, 0, sizeof(*result));
        result->called = 1;
        if (!FaultGuardCall4((uintptr_t)original, test_items[i].id,
                             (uintptr_t)item_db, 0, 0, &info)) {
            result->faulted = 1;
            result->fail = "ItemInfoLookup call faulted";
            continue;
        }
        result->info = info;
        if (!info) {
            result->fail = "ItemInfoLookup returned NULL";
            continue;
        }
        result->name_ok = read_debug_name(info, result->debug_name,
                                          sizeof(result->debug_name),
                                          &result->debug_len);
        if (!result->name_ok) {
            result->fail = "debug name at +0x820 unreadable";
            continue;
        }
        result->stack_ok = read_max_stack(info, &result->max_stack);
        if (!result->stack_ok) {
            result->fail = "maxStack at +0x14 unreadable";
            continue;
        }
        if (strcmp(result->debug_name, test_items[i].catalog_name) != 0) {
            result->fail = "debug name does not match the catalog";
            continue;
        }
        if (result->max_stack == RAL_MAX_STACK &&
            test_items[i].catalog_max_stack != RAL_MAX_STACK) {
            /* Debug name matches; a 65k stack is likely RAL's change, not a
               broken id bridge. Counts as a pass, and is logged as such. */
            result->ral_stack = 1;
        } else if (result->max_stack != test_items[i].catalog_max_stack) {
            result->fail = "maxStack does not match the catalog";
            continue;
        }
        result->pass = 1;
    }
    InterlockedExchange(&lookups_done, 1);
}

/* Runs on the game's UI thread once per UiCommandLoop call. */
static void ui_command_loop_hook(void* app) {
    const UiCommandLoopFn next = (UiCommandLoopFn)InterlockedCompareExchangePointer(
        &original_ui_command_loop, NULL, NULL);
    uintptr_t ui = 0, client = 0;
    const char* reason = app
        ? ResolveClientFromApp(CodeCopy, (uintptr_t)app, &ui, &client)
        : "UiCommandLoop app argument is null";
    InterlockedExchangePointer(&captured_app, app);
    InterlockedExchangePointer(&captured_ui, (PVOID)ui);
    InterlockedExchangePointer(&captured_client, (PVOID)client);
    InterlockedExchangePointer(&captured_reason, (PVOID)(uintptr_t)reason);
    InterlockedIncrement(&callback_count);
    /* Gate the test run on in-world evidence: the client pointer must be
       ready AND at least one in-world game call must have been captured.
       Never fall back to the first-learned db. */
    if (client && InterlockedCompareExchange(&capture_valid, 0, 0) &&
        InterlockedCompareExchange(&lookups_started, 1, 0) == 0)
        run_lookups();
    next(app);
}

/* ---- setup (probe thread) --------------------------------------------- */

#ifdef PHASE_D_TEST_HOST
static const char* resolve_addresses(HANDLE log) {
    char value[32];
    const DWORD length =
        GetEnvironmentVariableA("PHASE_D_TEST_HOST", value, sizeof(value));
    const struct IdProbeAddresses* host;
    if (!length || length >= sizeof(value)) return "PHASE_D_TEST_HOST is not set";
    host = (const struct IdProbeAddresses*)(uintptr_t)strtoull(value, NULL, 16);
    if (!host) return "PHASE_D_TEST_HOST is invalid";
    addresses = *host;
    log_line(log, "[test] simulated host build; not for use in the game");
    return NULL;
}
#else
static const char* check_function(HANDLE log, const char* name, uintptr_t address,
                                  uintptr_t image_base) {
    unsigned char bytes[32];
    char text[96];
    if (!CodeCopy(address, bytes, sizeof(bytes))) return "a game function is unreadable";
    if (item_lookup_entry_is_original(bytes, sizeof(bytes))) {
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
    const uintptr_t image_base = (uintptr_t)GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    const char* error;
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
    addresses.ui_loop = image_base + UI_LOOP_RVA;
    addresses.item_lookup = image_base + ITEM_LOOKUP_RVA;
    error = check_function(log, "ItemInfoLookup", addresses.item_lookup, image_base);
    return error;
}
#endif

static const char* install_hooks(HANDLE log) {
    struct UiEntryHookInfo ui_info;
    struct ItemLookupHookInfo lookup_info;
    HMODULE pinned = NULL;
    char bytes[96];
    const char* error;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_PIN,
                            (LPCWSTR)&own_module, &pinned))
        return "could not pin probe DLL for hook lifetime";
    if (!FaultGuardInstall()) return "could not register the fault guard";

    /* UiCommandLoop first: it initializes MinHook for both hooks. */
    error = InstallUiEntryHook((void*)addresses.ui_loop, (void*)&ui_command_loop_hook,
                               &original_ui_command_loop, &ui_info);
    log_line(log, "[entry] state=%s; bytes=%s", UiEntryKindName(ui_info.kind),
             hex_bytes(bytes, sizeof(bytes), ui_info.before, sizeof(ui_info.before)));
    if (ui_info.existing_destination)
        log_line(log, "[entry] existing hook leads to 0x%llx; it stays in the chain",
                 (unsigned long long)ui_info.existing_destination);
    if (error) return error;
    log_line(log, "[hook] installed at UiCommandLoop entry");

    error = install_item_lookup_hook((void*)addresses.item_lookup,
                                     (void*)&item_lookup_detour,
                                     &original_item_lookup, &lookup_info);
    if (lookup_info.kind == UI_ENTRY_ORIGINAL)
        log_line(log, "[lookup] ItemInfoLookup entry: original prologue");
    else if (lookup_info.kind != UI_ENTRY_UNKNOWN)
        log_line(log, "[lookup] ItemInfoLookup entry: %s leads to "
                      "0x%llx; it stays in the chain",
                 UiEntryKindName(lookup_info.kind),
                 (unsigned long long)lookup_info.existing_destination);
    if (error) return error;
    log_line(log, "[lookup] ItemInfoLookup hook installed");
    return NULL;
}

/* ---- reporting (probe thread) ----------------------------------------- */

/* Logs the diagnostic evidence once the test run is done: the db set
   snapshot, the sampled game lookups, the replay outcome, and the thread
   ids. Called once, from the probe thread, before log_results. */
static void log_diagnostics(HANDLE log) {
    LONG i, j, stored = 0, distinct = 0;
    LONG extra = InterlockedCompareExchange(&db_set_extra, 0, 0);
    PVOID seen_dbs[DB_SET_CAP];
    LONG seen_calls[DB_SET_CAP];
    LONG seen_ready[DB_SET_CAP];
    uint32_t seen_ids[SAMPLE_CAP];

    for (i = 0; i < (LONG)DB_SET_CAP; ++i) {
        PVOID db = InterlockedCompareExchangePointer(&db_set[i].db, NULL, NULL);
        int dup = 0;
        if (!db) continue;
        ++stored;
        for (j = 0; j < distinct; ++j)
            if (seen_dbs[j] == db) dup = 1;
        if (dup) continue;
        seen_dbs[distinct] = db;
        seen_calls[distinct] =
            InterlockedCompareExchange(&db_set[i].first_call, 0, 0);
        seen_ready[distinct] =
            InterlockedCompareExchange(&db_set[i].client_ready, 0, 0);
        ++distinct;
    }
    log_line(log, "[dbset] distinct itemDb pointers seen: %ld (stored %ld, "
                  "beyond cap %ld)",
             (long)(distinct + extra), (long)stored, (long)extra);
    for (i = 0; i < distinct; ++i)
        log_line(log, "[dbset] 0x%llx first seen at game call %ld, client %s",
                 (unsigned long long)seen_dbs[i], (long)seen_calls[i],
                 seen_ready[i] ? "ready" : "null");

    distinct = 0;
    for (i = 0; i < (LONG)SAMPLE_CAP; ++i) {
        uint32_t id = samples[i].id;
        int dup = 0;
        if (!id) continue;
        for (j = 0; j < distinct; ++j)
            if (seen_ids[j] == id) dup = 1;
        if (dup) continue;
        seen_ids[distinct++] = id;
        log_line(log, "[sample] id=0x%08lx db=0x%llx game returned %s "
                      "(game call %ld)",
                 (unsigned long)id, (unsigned long long)samples[i].db,
                 samples[i].non_null ? "non-NULL" : "NULL",
                 (long)samples[i].call_no);
    }

    if (!replay.called) {
        log_line(log, "[replay] skipped: no captured in-world call to replay");
    } else if (replay.faulted) {
        log_line(log, "[replay] id=0x%08lx db=0x%llx game returned 0x%llx; "
                      "replay call faulted FAIL",
                 (unsigned long)replay.id, (unsigned long long)replay.db,
                 (unsigned long long)replay.game_result);
    } else {
        log_line(log, "[replay] id=0x%08lx db=0x%llx game returned 0x%llx; "
                      "replay returned 0x%llx %s%s",
                 (unsigned long)replay.id, (unsigned long long)replay.db,
                 (unsigned long long)replay.game_result,
                 (unsigned long long)replay.info,
                 replay.pass ? "PASS" : "FAIL",
                 replay.info && replay.info != replay.game_result
                     ? " (different pointer)"
                     : (replay.info ? " (same pointer)" : ""));
    }
    log_line(log, "[thread] ui thread=%ld last game call thread=%ld (%s)",
             (long)replay.ui_thread, (long)replay.game_thread,
             replay.ui_thread == replay.game_thread ? "same" : "different");
}

static void log_results(HANDLE log) {
    size_t i;
    int passes = 0;
    for (i = 0; i < TEST_ITEM_COUNT; ++i) {
        const struct item_result* result = &results[i];
        if (result->pass) {
            ++passes;
            if (result->ral_stack)
                log_line(log, "[item] 0x%08lx %s: info=0x%llx debug=\"%s\" "
                              "maxStack=65535 catalog=%u PASS (maxStack 65535, "
                              "likely RAL; debug name matches)",
                         (unsigned long)test_items[i].id, test_items[i].catalog_name,
                         (unsigned long long)result->info, result->debug_name,
                         test_items[i].catalog_max_stack);
            else
                log_line(log, "[item] 0x%08lx %s: info=0x%llx debug=\"%s\" maxStack=%u "
                              "catalog=%u PASS",
                         (unsigned long)test_items[i].id, test_items[i].catalog_name,
                         (unsigned long long)result->info, result->debug_name,
                         result->max_stack, test_items[i].catalog_max_stack);
        } else if (result->faulted) {
            log_line(log, "[item] 0x%08lx %s: ItemInfoLookup call faulted FAIL",
                     (unsigned long)test_items[i].id, test_items[i].catalog_name);
        } else if (!result->info) {
            log_line(log, "[item] 0x%08lx %s: ItemInfoLookup returned NULL FAIL",
                     (unsigned long)test_items[i].id, test_items[i].catalog_name);
        } else if (!result->name_ok) {
            log_line(log, "[item] 0x%08lx %s: info=0x%llx debug name unreadable FAIL",
                     (unsigned long)test_items[i].id, test_items[i].catalog_name,
                     (unsigned long long)result->info);
        } else if (!result->stack_ok) {
            log_line(log, "[item] 0x%08lx %s: info=0x%llx debug=\"%s\" maxStack "
                          "unreadable FAIL",
                     (unsigned long)test_items[i].id, test_items[i].catalog_name,
                     (unsigned long long)result->info, result->debug_name);
        } else {
            log_line(log, "[item] 0x%08lx %s: info=0x%llx debug=\"%s\" maxStack=%u "
                          "catalog=%u FAIL (%s)",
                     (unsigned long)test_items[i].id, test_items[i].catalog_name,
                     (unsigned long long)result->info, result->debug_name,
                     result->max_stack, test_items[i].catalog_max_stack,
                     result->fail ? result->fail : "mismatch");
        }
    }
    if (passes == (int)TEST_ITEM_COUNT)
        log_line(log, "[result] %d of %d PASS - the id bridge holds: live "
                      "ItemStack.id equals the catalog id, and ItemInfoLookup "
                      "agrees on debug name and maxStack",
                 passes, (int)TEST_ITEM_COUNT);
    else
        log_line(log, "[result] %d of %d PASS - STOP: see the FAIL lines above; "
                      "do not start step 3 on a mismatch",
                 passes, (int)TEST_ITEM_COUNT);
}

static DWORD WINAPI probe_thread(void* unused) {
    HANDLE log = open_log();
    uintptr_t logged_client = 0, logged_first_db = 0, logged_world_db = 0;
    LONG status_callbacks = 0;
    DWORD last_wait_log = 0, last_status = GetTickCount();
    const char* last_wait_reason = NULL;
    const char* error;
    int first_callback_logged = 0, results_logged = 0;
    (void)unused;
    if (log == INVALID_HANDLE_VALUE) return 1;

    log_line(log, "Phase D id probe " PROBE_VERSION " (step 2B diagnostic, read only)");
    log_line(log, "Tracks the itemDb pointers the game itself passes, replays "
                  "one live game call, and re-runs the four test lookups with "
                  "the fresh in-world db; writes nothing to game data.");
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
        const uintptr_t first_db = (uintptr_t)InterlockedCompareExchangePointer(
            &learned_item_db, NULL, NULL);
        const uintptr_t world_db = (uintptr_t)InterlockedCompareExchangePointer(
            &in_world_item_db, NULL, NULL);
        const LONG first_call =
            InterlockedCompareExchange(&learned_first_call, 0, 0);
        const LONG first_ready =
            InterlockedCompareExchange(&learned_client_ready, 0, 0);
        const LONG world_call = InterlockedCompareExchange(&in_world_call, 0, 0);
        const LONG captured = InterlockedCompareExchange(&capture_valid, 0, 0);
        const LONG calls = InterlockedCompareExchange(&lookup_calls, 0, 0);
        const DWORD now = GetTickCount();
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
        if (first_db && first_db != logged_first_db) {
            log_line(log, "[db] first itemDb: 0x%llx (game call %ld, client %s)",
                     (unsigned long long)first_db, (long)first_call,
                     first_ready ? "ready" : "null");
            logged_first_db = first_db;
        }
        if (world_db && world_db != logged_world_db) {
            log_line(log, "[db] in-world itemDb: 0x%llx (game call %ld, client ready)",
                     (unsigned long long)world_db, (long)world_call);
            logged_world_db = world_db;
        }
        if (!reason && !client) reason = "client pointer was not captured";
        if (!reason && !captured) {
            if (!world_call)
                reason = "client ready but no in-world ItemInfoLookup call "
                         "captured yet";
            else
                reason = "in-world ItemInfoLookup calls seen but none returned "
                         "non-NULL yet";
        }
        if (InterlockedCompareExchange(&lookups_done, 0, 0) && !results_logged) {
            log_diagnostics(log);
            log_results(log);
            results_logged = 1;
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
            log_line(log, "[live] callbacks=%lu (+%lu) lookup calls=%ld firstDb=0x%llx "
                          "inWorldDb=0x%llx captured=%ld lookups done=%ld faults recovered=%ld",
                     (unsigned long)callbacks, (unsigned long)(callbacks - status_callbacks),
                     (long)calls, (unsigned long long)first_db,
                     (unsigned long long)world_db, (long)captured,
                     (long)InterlockedCompareExchange(&lookups_done, 0, 0),
                     FaultGuardFaults());
            status_callbacks = callbacks;
            last_status = now;
        }
        Sleep(POLL_INTERVAL_MS);
    }
    CloseHandle(log);
    return 0;
}

__declspec(dllexport) const char* PhaseDIdProbeVersion(void) {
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
