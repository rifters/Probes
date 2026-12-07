/* Phase D step 2 probe: calls ItemInfoLookup live for the four test items and
   logs each debug name and maxStack against the catalog. It reads game memory
   and calls one game lookup function; it never writes game data. */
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

#define PROBE_VERSION "0.1.0"
#define EXPECTED_GAME_TIMESTAMP 1796228141u
#define EXPECTED_IMAGE_SIZE 44544000u
#define ITEM_LOOKUP_RVA 0x00eb4fc0u
#define UI_LOOP_RVA 0x00856b60u
#define ITEM_DEBUG_NAME_OFFSET 0x820u
#define ITEM_MAX_STACK_OFFSET 0x14u
#define MAX_DEBUG_NAME 512u
#define MAX_DEBUG_LEN 400u /* QD BlobText rejects longer names */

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
    wcscpy(path + length, L"phase-d-idprobe.log");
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

/* Minimal: learn the item database from the game's own calls, then call the
   original. No logging, no allocation, no guarded calls in here. */
static uint8_t* item_lookup_detour(uint32_t itemId, void* itemDb) {
    const ItemInfoLookupFn next =
        (ItemInfoLookupFn)InterlockedCompareExchangePointer(
            &original_item_lookup, NULL, NULL);
    if (itemDb)
        InterlockedCompareExchangePointer(&learned_item_db, itemDb, NULL);
    InterlockedIncrement(&lookup_calls);
    return next(itemId, itemDb);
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

/* Runs once, on the UI thread, after the item database is learned. Calls the
   original ItemInfoLookup (through the trampoline, so a chained mod stays in
   the chain) for each test item and records the outcome. Fills results[] and
   sets lookups_done; the probe thread does the logging. */
static void run_lookups(void) {
    const ItemInfoLookupFn original =
        (ItemInfoLookupFn)InterlockedCompareExchangePointer(
            &original_item_lookup, NULL, NULL);
    void* item_db =
        InterlockedCompareExchangePointer(&learned_item_db, NULL, NULL);
    size_t i;
    if (!original || !item_db) return;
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
        if (result->max_stack != test_items[i].catalog_max_stack) {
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
    if (client && InterlockedCompareExchangePointer(&learned_item_db, NULL, NULL) &&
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

static void log_results(HANDLE log) {
    size_t i;
    int passes = 0;
    for (i = 0; i < TEST_ITEM_COUNT; ++i) {
        const struct item_result* result = &results[i];
        if (result->pass) {
            ++passes;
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
    uintptr_t logged_client = 0, logged_db = 0;
    LONG status_callbacks = 0;
    DWORD last_wait_log = 0, last_status = GetTickCount();
    const char* last_wait_reason = NULL;
    const char* error;
    int first_callback_logged = 0, results_logged = 0;
    (void)unused;
    if (log == INVALID_HANDLE_VALUE) return 1;

    log_line(log, "Phase D id probe " PROBE_VERSION " (step 2, read only)");
    log_line(log, "Calls ItemInfoLookup live for the four test items and compares "
                  "debug name and maxStack with the catalog; writes nothing to "
                  "game data.");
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
        const uintptr_t db = (uintptr_t)InterlockedCompareExchangePointer(
            &learned_item_db, NULL, NULL);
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
        if (db && db != logged_db) {
            log_line(log, "[db] itemDb learned: 0x%llx (from game call %ld)",
                     (unsigned long long)db, (long)calls);
            logged_db = db;
        }
        if (!reason && !db)
            reason = "itemDb not learned yet: ItemInfoLookup has not been called "
                     "by the game";
        if (!reason && !client) reason = "client pointer was not captured";
        if (InterlockedCompareExchange(&lookups_done, 0, 0) && !results_logged) {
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
            log_line(log, "[live] callbacks=%lu (+%lu) lookup calls=%ld itemDb=0x%llx "
                          "lookups done=%ld faults recovered=%ld",
                     (unsigned long)callbacks, (unsigned long)(callbacks - status_callbacks),
                     (long)calls, (unsigned long long)db,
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
