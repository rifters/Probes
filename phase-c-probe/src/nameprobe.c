#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "client_chain.h"
#include "direct_hook.h"

typedef void (*UiCommandLoopFn)(void*);

#define PROBE_VERSION "0.3.0"
#define EXPECTED_GAME_TIMESTAMP 1796228141u
#define EXPECTED_IMAGE_SIZE 44544000u
#define UI_COMMAND_LOOP_RVA 0x00856b60u

#define MAX_CAPACITY 65536u
#define MAX_TEXT_LENGTH 4096u
#define MAX_BASELINE_LINES 64u
#define KNOWN_SLOTS 131072u /* power of two, twice MAX_CAPACITY */
#ifdef PHASE_C_TEST_HOST
#define POLL_INTERVAL_MS 200u
#define STATUS_INTERVAL_MS 1000u
#else
#define POLL_INTERVAL_MS 2000u
#define STATUS_INTERVAL_MS 10000u
#endif

static HMODULE own_module;
static volatile LONG stop_requested;
static PVOID volatile original_ui_command_loop;
static volatile LONG callback_count;
static volatile LONG callback_thread;
static PVOID volatile captured_app;
static PVOID volatile captured_ui;
static PVOID volatile captured_client;
static PVOID volatile captured_reason;

struct known_entry {
    uint64_t id;
    uint64_t text_hash;
};

struct store_state {
    struct known_entry* known;
    uintptr_t store;
    uint64_t capacity;
    uint64_t occupied;
    uint64_t readable;
    unsigned long changes;
    unsigned int listed;
    int baseline_done;
};

static int read_memory(uintptr_t address, void* output, SIZE_T length) {
    SIZE_T copied = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), (const void*)address,
                                        output, length, &copied) &&
           copied == length;
}

static void append_log(HANDLE file, const char* text) {
    DWORD written = 0;
    const DWORD size = (DWORD)strlen(text);
    if (!WriteFile(file, text, size, &written, NULL) || written != size)
        OutputDebugStringA("Phase C name probe: log write failed\n");
}

static HANDLE open_log(void) {
    WCHAR path[32768];
    DWORD length = GetModuleFileNameW(own_module, path,
                                      (DWORD)(sizeof(path) / sizeof(path[0])));
    if (!length || length >= sizeof(path) / sizeof(path[0])) return INVALID_HANDLE_VALUE;
    while (length && path[length - 1] != L'\\' && path[length - 1] != L'/') --length;
    if (!length || length + 24 >= sizeof(path) / sizeof(path[0]))
        return INVALID_HANDLE_VALUE;
    wcscpy(path + length, L"phase-c-nameprobe.log");
    return CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
}

static void format_bytes(char* output, size_t output_size,
                         const unsigned char* bytes, size_t count) {
    size_t i, used = 0;
    output[0] = '\0';
    for (i = 0; i < count && used + 4 <= output_size; ++i)
        used += (size_t)snprintf(output + used, output_size - used, "%s%02X",
                                 i ? " " : "", bytes[i]);
}

/* Runs on the game's UI thread once per UiCommandLoop call. It only reads two
   pointers and records them; all logging happens on the probe's own thread. */
static void ui_command_loop_hook(void* app) {
    const UiCommandLoopFn next = (UiCommandLoopFn)InterlockedCompareExchangePointer(
        &original_ui_command_loop, NULL, NULL);
    uintptr_t ui = 0, client = 0;
    const char* reason = app
        ? ResolveClientFromApp(read_memory, (uintptr_t)app, &ui, &client)
        : "UiCommandLoop app argument is null";
    InterlockedExchangePointer(&captured_app, app);
    InterlockedExchangePointer(&captured_ui, (PVOID)ui);
    InterlockedExchangePointer(&captured_client, (PVOID)client);
    InterlockedExchangePointer(&captured_reason, (PVOID)(uintptr_t)reason);
    InterlockedExchange(&callback_thread, (LONG)GetCurrentThreadId());
    InterlockedIncrement(&callback_count);
    next(app);
}

static const char* install_hook(HANDLE log, uintptr_t target) {
    struct UiEntryHookInfo info;
    HMODULE pinned = NULL;
    char bytes[64];
    char line[224];
    const char* error;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_PIN,
                            (LPCWSTR)&own_module, &pinned))
        return "could not pin probe DLL for hook lifetime";
    error = InstallUiEntryHook((void*)target, (void*)&ui_command_loop_hook,
                               &original_ui_command_loop, &info);
    format_bytes(bytes, sizeof(bytes), info.before, sizeof(info.before));
    snprintf(line, sizeof(line), "[entry] state=%s; bytes=%s\r\n",
             UiEntryKindName(info.kind), bytes);
    append_log(log, line);
    if (info.existing_destination) {
        snprintf(line, sizeof(line),
                 "[entry] existing hook leads to 0x%llx; it stays in the chain after this probe\r\n",
                 (unsigned long long)info.existing_destination);
        append_log(log, line);
    }
    if (error) return error;
    format_bytes(bytes, sizeof(bytes), info.after, sizeof(info.after));
    snprintf(line, sizeof(line),
             "[hook] installed at UiCommandLoop entry; bytes now=%s; continues at 0x%llx\r\n",
             bytes,
             (unsigned long long)(uintptr_t)InterlockedCompareExchangePointer(
                 &original_ui_command_loop, NULL, NULL));
    append_log(log, line);
    return NULL;
}

#ifdef PHASE_C_TEST_HOST
/* Test build only: a simulated host passes the function to hook. */
static const char* resolve_target(HANDLE log, uintptr_t* target) {
    char value[32];
    const DWORD length =
        GetEnvironmentVariableA("PHASE_C_TEST_TARGET", value, sizeof(value));
    if (!length || length >= sizeof(value))
        return "PHASE_C_TEST_TARGET is not set";
    *target = (uintptr_t)strtoull(value, NULL, 16);
    append_log(log, "[test] simulated host build; not for use in the game\r\n");
    return *target ? NULL : "PHASE_C_TEST_TARGET is invalid";
}
#else
static const char* resolve_target(HANDLE log, uintptr_t* target) {
    const uintptr_t image_base = (uintptr_t)GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    char line[160];
    if (!read_memory(image_base, &dos, sizeof(dos)) ||
        dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        !read_memory(image_base + (uintptr_t)dos.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64)
        return "unsupported or unreadable game PE";
    snprintf(line, sizeof(line), "[game] timestamp=%lu image_size=%lu\r\n",
             (unsigned long)nt.FileHeader.TimeDateStamp,
             (unsigned long)nt.OptionalHeader.SizeOfImage);
    append_log(log, line);
    if (nt.FileHeader.TimeDateStamp != EXPECTED_GAME_TIMESTAMP ||
        nt.OptionalHeader.SizeOfImage != EXPECTED_IMAGE_SIZE)
        return "not Enshrouded build 1317040; nothing was hooked";
    if (image_base > UINTPTR_MAX - UI_COMMAND_LOOP_RVA)
        return "game image base overflow";
    *target = image_base + UI_COMMAND_LOOP_RVA;
    snprintf(line, sizeof(line), "[target] UiCommandLoop RVA=0x%08lx address=0x%llx\r\n",
             (unsigned long)UI_COMMAND_LOOP_RVA, (unsigned long long)*target);
    append_log(log, line);
    return NULL;
}
#endif

static int read_entry(uintptr_t entry, char* text,
                      size_t text_capacity, uint64_t* length) {
    uintptr_t text_pointer;
    uint64_t text_length;
    unsigned char buffer[MAX_TEXT_LENGTH];
    size_t i;
    if (entry > UINTPTR_MAX - 0x28 ||
        !read_memory(entry + 0x18, &text_pointer, sizeof(text_pointer)) ||
        !read_memory(entry + 0x20, &text_length, sizeof(text_length)) ||
        !text_pointer || !text_length || text_length > MAX_TEXT_LENGTH ||
        text_length >= text_capacity)
        return 0;
    if (!read_memory(text_pointer, buffer, (SIZE_T)text_length)) return 0;
    for (i = 0; i < (size_t)text_length; ++i)
        text[i] = buffer[i] < 0x20 || buffer[i] == 0x7f ? ' ' : (char)buffer[i];
    text[text_length] = '\0';
    *length = text_length;
    return 1;
}

static uint64_t hash_text(const char* text, size_t length) {
    uint64_t hash = UINT64_C(14695981039346656037);
    size_t i;
    for (i = 0; i < length; ++i) {
        hash ^= (unsigned char)text[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

/* The slot for id, or an empty slot to claim; NULL only if the table is full. */
static struct known_entry* known_find(struct known_entry* table, uint64_t id) {
    const uint32_t start =
        (uint32_t)((id * UINT64_C(0x9e3779b97f4a7c15)) >> 47) & (KNOWN_SLOTS - 1);
    uint32_t probe;
    for (probe = 0; probe < KNOWN_SLOTS; ++probe) {
        struct known_entry* slot = &table[(start + probe) & (KNOWN_SLOTS - 1)];
        if (slot->id == id || slot->id == 0) return slot;
    }
    return NULL;
}

static void emit_entry(HANDLE log, const char* tag, uint64_t id, uint64_t length,
                       const char* text) {
    char line[MAX_TEXT_LENGTH + 128];
    const int written = snprintf(line, sizeof(line),
                                 "[%s] id=%llu length=%llu text=%s\r\n",
                                 tag, (unsigned long long)id,
                                 (unsigned long long)length, text);
    if (written > 0 && (size_t)written < sizeof(line)) append_log(log, line);
}

/* Reads the custom string store at client + 0xf0. Entries are tracked by id,
   so a renamed chest shows up as [new] or [changed] even if the map rehashes. */
static const char* scan_store(HANDLE log, uintptr_t client,
                              struct store_state* state) {
    uintptr_t store, used, keys, entries;
    uint64_t capacity;
    uint64_t* used_words = NULL;
    uint64_t* key_values = NULL;
    uintptr_t* entry_values = NULL;
    size_t word_count;
    uint64_t i, occupied = 0, readable = 0;
    const char* error = NULL;
    char line[224];

    if (client > UINTPTR_MAX - 0xf7) return "client+0xf0 address overflow";
    if (!read_memory(client + 0xf0, &store, sizeof(store)))
        return "client+0xf0 unreadable";
    if (!store) return "client+0xf0 string-store pointer is null";
    if (store > UINTPTR_MAX - 0x1d8) return "store field address overflow";
    if (!read_memory(store + 0x1a0, &capacity, sizeof(capacity)))
        return "store+0x1a0 capacity unreadable";
    if (!capacity || capacity > MAX_CAPACITY)
        return "store+0x1a0 capacity is not in 1..65536; layout differs on this build";
    if (!read_memory(store + 0x198, &used, sizeof(used)))
        return "store+0x198 occupancy pointer unreadable";
    if (!used) return "store+0x198 occupancy pointer is null";
    if (!read_memory(store + 0x1b8, &keys, sizeof(keys)))
        return "store+0x1b8 keys pointer unreadable";
    if (!keys) return "store+0x1b8 keys pointer is null";
    if (!read_memory(store + 0x1d0, &entries, sizeof(entries)))
        return "store+0x1d0 entries pointer unreadable";
    if (!entries) return "store+0x1d0 entries pointer is null";

    if (!state->known) {
        state->known = (struct known_entry*)HeapAlloc(
            GetProcessHeap(), HEAP_ZERO_MEMORY,
            (size_t)KNOWN_SLOTS * sizeof(*state->known));
        if (!state->known) return "id table allocation failed";
    }
    if (store != state->store) {
        memset(state->known, 0, (size_t)KNOWN_SLOTS * sizeof(*state->known));
        state->store = store;
        state->capacity = capacity;
        state->baseline_done = 0;
        state->listed = 0;
        snprintf(line, sizeof(line),
                 "[store] ready store(client+0xf0)=0x%llx capacity=%llu; reading baseline\r\n",
                 (unsigned long long)store, (unsigned long long)capacity);
        append_log(log, line);
    } else if (capacity != state->capacity) {
        snprintf(line, sizeof(line), "[store] capacity changed %llu -> %llu\r\n",
                 (unsigned long long)state->capacity, (unsigned long long)capacity);
        append_log(log, line);
        state->capacity = capacity;
    }

    word_count = (size_t)((capacity + 63) / 64);
    used_words = (uint64_t*)HeapAlloc(GetProcessHeap(), 0,
                                      word_count * sizeof(*used_words));
    key_values = (uint64_t*)HeapAlloc(GetProcessHeap(), 0,
                                      (size_t)capacity * sizeof(*key_values));
    entry_values = (uintptr_t*)HeapAlloc(GetProcessHeap(), 0,
                                         (size_t)capacity * sizeof(*entry_values));
    if (!used_words || !key_values || !entry_values) {
        error = "store snapshot allocation failed";
        goto cleanup;
    }
    if (!read_memory(used, used_words, word_count * sizeof(*used_words))) {
        error = "store occupancy bitmap unreadable";
        goto cleanup;
    }
    if (!read_memory(keys, key_values,
                     (SIZE_T)(capacity * sizeof(*key_values)))) {
        error = "store key array unreadable";
        goto cleanup;
    }
    if (!read_memory(entries, entry_values,
                     (SIZE_T)(capacity * sizeof(*entry_values)))) {
        error = "store entry array unreadable";
        goto cleanup;
    }

    for (i = 0; i < capacity; ++i) {
        struct known_entry* known;
        char text[MAX_TEXT_LENGTH + 1];
        uint64_t text_length, text_hash;
        if (!(used_words[i >> 6] & (UINT64_C(1) << (i & 63)))) continue;
        ++occupied;
        if (!entry_values[i] || !key_values[i] ||
            !read_entry(entry_values[i], text, sizeof(text), &text_length))
            continue;
        ++readable;
        text_hash = hash_text(text, (size_t)text_length);
        known = known_find(state->known, key_values[i]);
        if (!known) continue;
        if (!known->id) {
            known->id = key_values[i];
            known->text_hash = text_hash;
            if (state->baseline_done) {
                emit_entry(log, "new", key_values[i], text_length, text);
                ++state->changes;
            } else if (state->listed < MAX_BASELINE_LINES) {
                emit_entry(log, "baseline", key_values[i], text_length, text);
                ++state->listed;
            }
        } else if (known->text_hash != text_hash) {
            known->text_hash = text_hash;
            if (state->baseline_done) {
                emit_entry(log, "changed", key_values[i], text_length, text);
                ++state->changes;
            }
        }
    }
    state->occupied = occupied;
    state->readable = readable;
    if (!state->baseline_done) {
        snprintf(line, sizeof(line),
                 "[store] baseline done; occupied=%llu readable=%llu listed=%u\r\n",
                 (unsigned long long)occupied, (unsigned long long)readable,
                 state->listed);
        append_log(log, line);
        if (occupied && !readable)
            append_log(log, "[warning] slots are occupied but no entry text is readable; "
                            "the entry layout (+0x18 text, +0x20 length) is probably different on this build\r\n");
        else if (!occupied)
            append_log(log, "[note] store is empty; name a chest and a [new] line should appear\r\n");
        state->baseline_done = 1;
    }

cleanup:
    if (used_words) HeapFree(GetProcessHeap(), 0, used_words);
    if (key_values) HeapFree(GetProcessHeap(), 0, key_values);
    if (entry_values) HeapFree(GetProcessHeap(), 0, entry_values);
    return error;
}

static DWORD WINAPI probe_thread(void* unused) {
    HANDLE log = open_log();
    struct store_state state;
    uintptr_t target = 0, logged_client = 0;
    LONG status_callbacks = 0;
    DWORD last_wait_log = 0, last_status = GetTickCount();
    const char* last_wait_reason = NULL;
    const char* error;
    char line[256];
    int first_callback_logged = 0;
    (void)unused;
    if (log == INVALID_HANDLE_VALUE) return 1;
    memset(&state, 0, sizeof(state));

    append_log(log, "Phase C chest-name probe " PROBE_VERSION "\r\n");
    append_log(log, "Hooks the UiCommandLoop entry and reads the client string store; "
                    "writes nothing to game data.\r\n");
    error = resolve_target(log, &target);
    if (!error) error = install_hook(log, target);
    if (error) {
        snprintf(line, sizeof(line), "[error] hook not installed: %s\r\n", error);
        append_log(log, line);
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

        if (!callbacks) {
            reason = "hook is installed but UiCommandLoop has not been called yet";
        } else if (!first_callback_logged) {
            snprintf(line, sizeof(line),
                     "[callback] first UiCommandLoop call seen; thread=%lu app=0x%llx\r\n",
                     (unsigned long)InterlockedCompareExchange(&callback_thread, 0, 0),
                     (unsigned long long)app);
            append_log(log, line);
            first_callback_logged = 1;
        }
        if (!reason && client) {
            if (client != logged_client) {
                snprintf(line, sizeof(line),
                         "[client] ready app=0x%llx ui(app+0x358e0)=0x%llx client(ui+0x1b8)=0x%llx\r\n",
                         (unsigned long long)app, (unsigned long long)ui,
                         (unsigned long long)client);
                append_log(log, line);
                logged_client = client;
            }
            reason = scan_store(log, client, &state);
        } else if (!reason) {
            reason = "client pointer was not captured";
        }
        if (reason) {
            if (reason != last_wait_reason || now - last_wait_log >= STATUS_INTERVAL_MS) {
                snprintf(line, sizeof(line), "[wait] %s\r\n", reason);
                append_log(log, line);
                if (callbacks) {
                    snprintf(line, sizeof(line),
                             "[chain] app=0x%llx ui(app+0x358e0)=0x%llx client(ui+0x1b8)=0x%llx\r\n",
                             (unsigned long long)app, (unsigned long long)ui,
                             (unsigned long long)client);
                    append_log(log, line);
                }
                last_wait_reason = reason;
                last_wait_log = now;
            }
        } else {
            last_wait_reason = NULL;
        }
        if (now - last_status >= STATUS_INTERVAL_MS) {
            snprintf(line, sizeof(line),
                     "[live] callbacks=%lu (+%lu) client=0x%llx store=0x%llx capacity=%llu "
                     "occupied=%llu readable=%llu new_or_changed=%lu\r\n",
                     (unsigned long)callbacks,
                     (unsigned long)(callbacks - status_callbacks),
                     (unsigned long long)client, (unsigned long long)state.store,
                     (unsigned long long)state.capacity,
                     (unsigned long long)state.occupied,
                     (unsigned long long)state.readable, state.changes);
            append_log(log, line);
            status_callbacks = callbacks;
            last_status = now;
        }
        Sleep(POLL_INTERVAL_MS);
    }
    if (state.known) HeapFree(GetProcessHeap(), 0, state.known);
    CloseHandle(log);
    return 0;
}

__declspec(dllexport) const char* PhaseCNameProbeVersion(void) {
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
