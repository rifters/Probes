#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "callsite.h"

typedef void (*UiCommandLoopFn)(void*);

static HMODULE own_module;
static volatile LONG stop_requested;
static PVOID volatile captured_app;
static PVOID volatile original_ui_command_loop;
static uint8_t* relay_page;

#define PROBE_VERSION "0.2.3"
#define EXPECTED_GAME_TIMESTAMP 1796228141u
#define EXPECTED_IMAGE_SIZE 44544000u
#define UI_COMMAND_LOOP_RVA 0x00856b60u
#define UI_LOOP_CALLSITE_RVA 0x008574b4u

#define MAX_CAPACITY 65536u
#define MAX_TEXT_LENGTH 4096u
#define POLL_INTERVAL_MS 2000u

struct slot_cache {
    uint64_t id;
    uintptr_t entry;
    uint64_t text_hash;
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

static const char* resolve_client_from_app(uintptr_t app, uintptr_t* ui,
                                           uintptr_t* client) {
    *ui = 0;
    *client = 0;
    if (app > UINTPTR_MAX - 0x352a0u)
        return "app+0x352a0 address overflow";
    if (!read_memory(app + 0x352a0u, ui, sizeof(*ui)))
        return "app+0x352a0 UI pointer unreadable";
    if (!*ui) return "app+0x352a0 UI pointer is null";
    if (*ui > UINTPTR_MAX - 0x1b8u)
        return "UI+0x1b8 address overflow";
    if (!read_memory(*ui + 0x1b8u, client, sizeof(*client)))
        return "UI+0x1b8 client pointer unreadable";
    if (!*client) return "UI+0x1b8 client pointer is null";
    return NULL;
}

static void* allocate_near(uintptr_t target) {
    SYSTEM_INFO info;
    uintptr_t center, distance;
    GetSystemInfo(&info);
    if (!info.dwAllocationGranularity) return NULL;
    center = target - target % info.dwAllocationGranularity;
    for (distance = 0; distance < 0x70000000u;
         distance += info.dwAllocationGranularity) {
        uintptr_t candidates[2];
        unsigned int i;
        candidates[0] = center <= UINTPTR_MAX - distance
                            ? center + distance
                            : 0;
        candidates[1] = center >= distance ? center - distance : 0;
        for (i = 0; i < 2; ++i) {
            void* allocation;
            intptr_t delta;
            if (!candidates[i]) continue;
            delta = (intptr_t)candidates[i] - (intptr_t)(target + 5);
            if (delta < INT32_MIN || delta > INT32_MAX) continue;
            allocation = VirtualAlloc((void*)candidates[i], info.dwPageSize,
                                      MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (allocation) return allocation;
        }
    }
    return NULL;
}

static void ui_command_loop_capture(void* app) {
    UiCommandLoopFn original = (UiCommandLoopFn)InterlockedCompareExchangePointer(
        &original_ui_command_loop, NULL, NULL);
    InterlockedExchangePointer(&captured_app, app);
    if (original)
        original(app);
    else
        OutputDebugStringA("Phase C name probe: original UiCommandLoop unavailable\n");
}

static const char* install_client_capture(HANDLE log, uintptr_t image_base) {
    uintptr_t site, target;
    int32_t new_displacement;
    unsigned char instruction[5];
    unsigned char expected_prefix[3];
    unsigned char relay_code[12] = {0x48, 0xb8};
    DWORD old_protection, ignored;
    SIZE_T bytes_written = 0;
    HMODULE pinned_module = NULL;
    intptr_t delta;
    char line[160];

    if (image_base > UINTPTR_MAX - UI_LOOP_CALLSITE_RVA ||
        image_base > UINTPTR_MAX - UI_COMMAND_LOOP_RVA)
        return "game image base overflow";
    site = image_base + UI_LOOP_CALLSITE_RVA;
    if (site < sizeof(expected_prefix) ||
        !read_memory(site, instruction, sizeof(instruction)))
        return "UiCommandLoop callsite unreadable";
    if (!read_memory(site - sizeof(expected_prefix), expected_prefix,
                     sizeof(expected_prefix)))
        return "UiCommandLoop app argument setup unreadable";
    target = image_base + UI_COMMAND_LOOP_RVA;
    snprintf(line, sizeof(line),
             "[callsite] RVA=0x%08lx observed=%02X %02X %02X | %02X %02X %02X %02X %02X\r\n",
             (unsigned long)UI_LOOP_CALLSITE_RVA,
             expected_prefix[0], expected_prefix[1], expected_prefix[2],
             instruction[0], instruction[1], instruction[2],
             instruction[3], instruction[4]);
    append_log(log, line);
    if (!IsExpectedUiCommandLoopCallsite(expected_prefix, instruction,
                                         site, target))
        return "UiCommandLoop callsite mismatch; expected 48 8B CE | E8 A7 F6 FF FF";

    relay_page = (uint8_t*)allocate_near(site);
    if (!relay_page) return "could not allocate a near relay page";
    {
        const uintptr_t detour = (uintptr_t)&ui_command_loop_capture;
        memcpy(relay_code + 2, &detour, sizeof(detour));
        relay_code[10] = 0xff;
        relay_code[11] = 0xe0;
    }
    memcpy(relay_page, relay_code, sizeof(relay_code));
    if (!VirtualProtect(relay_page, sizeof(relay_code), PAGE_EXECUTE_READ,
                        &old_protection))
        return "could not protect relay page";
    FlushInstructionCache(GetCurrentProcess(), relay_page, sizeof(relay_code));

    delta = (intptr_t)relay_page - (intptr_t)(site + sizeof(instruction));
    if (delta < INT32_MIN || delta > INT32_MAX)
        return "relay page is outside rel32 range";
    new_displacement = (int32_t)delta;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_PIN,
                            (LPCWSTR)&own_module, &pinned_module))
        return "could not pin probe DLL for hook lifetime";
    InterlockedExchangePointer(&original_ui_command_loop, (PVOID)target);
    if (!VirtualProtect((void*)site, sizeof(instruction), PAGE_EXECUTE_READWRITE,
                        &old_protection))
        return "could not make the callsite writable";
    if (!read_memory(site, instruction, sizeof(instruction)) ||
        !IsExpectedUiCommandLoopCallsite(expected_prefix, instruction,
                                         site, target)) {
        if (!VirtualProtect((void*)site, sizeof(instruction), old_protection,
                            &ignored))
            return "callsite changed and original page protection restore failed";
        return "UiCommandLoop callsite changed during installation";
    }
    if (!WriteProcessMemory(GetCurrentProcess(), (void*)(site + 1),
                            &new_displacement, sizeof(new_displacement),
                            &bytes_written) ||
        bytes_written != sizeof(new_displacement)) {
        SIZE_T restored = 0;
        const BOOL restored_ok =
            WriteProcessMemory(GetCurrentProcess(), (void*)(site + 1),
                               instruction + 1, sizeof(instruction) - 1,
                               &restored) &&
            restored == sizeof(instruction) - 1;
        if (restored_ok)
            FlushInstructionCache(GetCurrentProcess(), (void*)site,
                                  sizeof(instruction));
        const BOOL protection_restored =
            VirtualProtect((void*)site, sizeof(instruction), old_protection,
                           &ignored);
        if (!restored_ok || !protection_restored)
            return "callsite write failed and rollback was incomplete";
        return "could not redirect UiCommandLoop callsite";
    }
    {
        int32_t verified_displacement = 0;
        if (!read_memory(site + 1, &verified_displacement,
                        sizeof(verified_displacement)) ||
            verified_displacement != new_displacement) {
            SIZE_T restored = 0;
            const BOOL restored_ok =
                WriteProcessMemory(GetCurrentProcess(), (void*)(site + 1),
                                   instruction + 1, sizeof(instruction) - 1,
                                   &restored) &&
                restored == sizeof(instruction) - 1;
            if (restored_ok)
                FlushInstructionCache(GetCurrentProcess(), (void*)site,
                                      sizeof(instruction));
            const BOOL protection_restored =
                VirtualProtect((void*)site, sizeof(instruction), old_protection,
                               &ignored);
            if (!restored_ok || !protection_restored)
                return "callsite verification failed and rollback was incomplete";
            return "callsite redirection did not verify";
        }
    }
    FlushInstructionCache(GetCurrentProcess(), (void*)site, sizeof(instruction));
    if (!VirtualProtect((void*)site, sizeof(instruction), old_protection,
                        &ignored))
        append_log(log, "[warning] callsite protection restore failed\r\n");

    snprintf(line, sizeof(line),
             "[hook] callsite RVA=0x%08lx target=0x%08lx; forwarding enabled\r\n",
             (unsigned long)UI_LOOP_CALLSITE_RVA,
             (unsigned long)UI_COMMAND_LOOP_RVA);
    append_log(log, line);
    return NULL;
}

static int read_entry(uintptr_t entry, char* text,
                      size_t text_capacity, uint64_t* length) {
    uintptr_t text_pointer;
    uint64_t text_length;
    unsigned char buffer[MAX_TEXT_LENGTH];
    size_t i;
    if (entry > UINTPTR_MAX - 0x20 ||
        !read_memory(entry + 0x18, &text_pointer, sizeof(text_pointer)) ||
        !read_memory(entry + 0x20, &text_length, sizeof(text_length)) ||
        !text_pointer || !text_length || text_length > MAX_TEXT_LENGTH ||
        text_length >= text_capacity)
        return 0;
    if (!read_memory(text_pointer, buffer, (SIZE_T)text_length)) return 0;
    for (i = 0; i < (size_t)text_length; ++i) {
        if (buffer[i] == '\r' || buffer[i] == '\n' || buffer[i] == '\0')
            text[i] = ' ';
        else
            text[i] = (char)buffer[i];
    }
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

static void emit_entry(HANDLE log, uint64_t id, uint64_t length,
                       const char* text, const char* reason) {
    char line[MAX_TEXT_LENGTH + 128];
    const int written = snprintf(line, sizeof(line),
                                 "[%s] id=%llu length=%llu text=%s\r\n",
                                 reason, (unsigned long long)id,
                                 (unsigned long long)length, text);
    if (written > 0 && (size_t)written < sizeof(line)) append_log(log, line);
}

static const char* scan_store(HANDLE log, uintptr_t client,
                              struct slot_cache** cache,
                              uint64_t* previous_capacity,
                              uintptr_t* previous_store, int* initialized) {
    uintptr_t store, used, keys, entries;
    uint64_t capacity;
    uint64_t* used_words = NULL;
    uint64_t* key_values = NULL;
    uintptr_t* entry_values = NULL;
    size_t word_count, cache_bytes;
    uint64_t i, occupied_count = 0;
    struct slot_cache* next_cache = NULL;
    const char* error = NULL;

    if (client > UINTPTR_MAX - 0xf7) return "client+0xf0 address overflow";
    if (!read_memory(client + 0xf0, &store, sizeof(store)))
        return "client+0xf0 unreadable";
    if (!store) return "client string-store pointer is null";
    if (store > UINTPTR_MAX - 0x1d8) return "store field address overflow";
    if (!read_memory(store + 0x1a0, &capacity, sizeof(capacity)))
        return "store capacity unreadable";
    if (!capacity || capacity > MAX_CAPACITY)
        return "store capacity outside expected range";
    if (!read_memory(store + 0x198, &used, sizeof(used)))
        return "store occupancy pointer unreadable";
    if (!used) return "store occupancy pointer is null";
    if (!read_memory(store + 0x1b8, &keys, sizeof(keys)))
        return "store keys pointer unreadable";
    if (!keys) return "store keys pointer is null";
    if (!read_memory(store + 0x1d0, &entries, sizeof(entries)))
        return "store entries pointer unreadable";
    if (!entries) return "store entries pointer is null";

    if (capacity != *previous_capacity || store != *previous_store) {
        if (capacity > SIZE_MAX / sizeof(**cache))
            return "store cache size overflow";
        cache_bytes = (size_t)capacity * sizeof(**cache);
        next_cache = (struct slot_cache*)HeapAlloc(GetProcessHeap(),
                                                   HEAP_ZERO_MEMORY, cache_bytes);
        if (!next_cache) return "store cache allocation failed";
        if (*cache) HeapFree(GetProcessHeap(), 0, *cache);
        *cache = next_cache;
        *previous_capacity = capacity;
        *previous_store = store;
        *initialized = 0;
        {
            char line[128];
            snprintf(line, sizeof(line),
                     "[store] ready capacity=%llu; establishing baseline\r\n",
                     (unsigned long long)capacity);
            append_log(log, line);
        }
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
        uintptr_t entry;
        uint64_t id;
        uint64_t text_hash;
        char text[MAX_TEXT_LENGTH + 1];
        uint64_t text_length;
        const int occupied =
            (used_words[i >> 6] & (UINT64_C(1) << (i & 63))) != 0;
        if (!occupied) {
            (*cache)[i].id = 0;
            (*cache)[i].entry = 0;
            (*cache)[i].text_hash = 0;
            continue;
        }
        ++occupied_count;
        entry = entry_values[i];
        id = key_values[i];
        if (!entry || !id) {
            (*cache)[i].id = 0;
            (*cache)[i].entry = 0;
            (*cache)[i].text_hash = 0;
            continue;
        }
        if (!read_entry(entry, text, sizeof(text), &text_length))
            continue;
        text_hash = hash_text(text, (size_t)text_length);
        if ((*cache)[i].id == id && (*cache)[i].entry == entry &&
            (*cache)[i].text_hash == text_hash)
            continue;
        if (*initialized)
            emit_entry(log, id, text_length, text, "new-or-changed");
        (*cache)[i].id = id;
        (*cache)[i].entry = entry;
        (*cache)[i].text_hash = text_hash;
    }
    if (!*initialized) {
        char line[128];
        snprintf(line, sizeof(line),
                 "[store] baseline established; occupied entries=%llu\r\n",
                 (unsigned long long)occupied_count);
        append_log(log, line);
        *initialized = 1;
    }
cleanup:
    if (used_words) HeapFree(GetProcessHeap(), 0, used_words);
    if (key_values) HeapFree(GetProcessHeap(), 0, key_values);
    if (entry_values) HeapFree(GetProcessHeap(), 0, entry_values);
    return error;
}

static DWORD WINAPI probe_thread(void* unused) {
    HANDLE log = open_log();
    uintptr_t image_base = (uintptr_t)GetModuleHandleW(NULL);
    struct slot_cache* cache = NULL;
    uint64_t capacity = 0;
    uintptr_t store = 0;
    uintptr_t previous_client = 0;
    int initialized = 0;
    DWORD last_wait_log = 0;
    char last_wait_reason[128] = "";
    (void)unused;
    if (log == INVALID_HANDLE_VALUE) return 1;

    append_log(log, "Phase C client-capture name probe " PROBE_VERSION "\r\n");
    append_log(log, "Redirects one verified callsite and forwards to UiCommandLoop; no inventory writes.\r\n");
    {
        IMAGE_DOS_HEADER dos;
        IMAGE_NT_HEADERS64 nt;
        char line[128];
        if (!read_memory(image_base, &dos, sizeof(dos)) ||
            dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
            !read_memory(image_base + dos.e_lfanew, &nt, sizeof(nt)) ||
            nt.Signature != IMAGE_NT_SIGNATURE ||
            nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
            append_log(log, "[error] unsupported or unreadable game PE\r\n");
            CloseHandle(log);
            return 1;
        }
        snprintf(line, sizeof(line), "[game] timestamp=%lu image_size=%lu\r\n",
                 (unsigned long)nt.FileHeader.TimeDateStamp,
                 (unsigned long)nt.OptionalHeader.SizeOfImage);
        append_log(log, line);
        if (nt.FileHeader.TimeDateStamp != EXPECTED_GAME_TIMESTAMP ||
            nt.OptionalHeader.SizeOfImage != EXPECTED_IMAGE_SIZE) {
            append_log(log, "[error] expected build 1317040 timestamp; probe stopped\r\n");
            CloseHandle(log);
            return 1;
        }
    }
    {
        const char* reason = install_client_capture(log, image_base);
        if (reason) {
            char line[192];
            snprintf(line, sizeof(line), "[error] client capture not installed: %s\r\n",
                     reason);
            append_log(log, line);
            CloseHandle(log);
            return 1;
        }
    }

    while (InterlockedCompareExchange(&stop_requested, 0, 0) == 0) {
        uintptr_t app = (uintptr_t)InterlockedCompareExchangePointer(
            &captured_app, NULL, NULL);
        uintptr_t ui = 0;
        uintptr_t client = 0;
        const char* reason = app
                                 ? resolve_client_from_app(app, &ui, &client)
                                 : "waiting for UiCommandLoop app argument";
        if (!reason && client != previous_client) {
            char line[128];
            snprintf(line, sizeof(line), "[client] ready address=0x%llx\r\n",
                     (unsigned long long)client);
            append_log(log, line);
            previous_client = client;
        }
        if (!reason)
            reason = scan_store(log, client, &cache, &capacity, &store,
                                &initialized);
        if (reason) {
            const DWORD now = GetTickCount();
            if (strcmp(last_wait_reason, reason) != 0 ||
                !last_wait_log || now - last_wait_log >= 10000) {
                char line[192];
                snprintf(line, sizeof(line), "[wait] %s\r\n", reason);
                append_log(log, line);
                if (app) {
                    snprintf(line, sizeof(line),
                             "[chain] app=0x%llx UI(+0x352a0)=0x%llx client(+0x1b8)=0x%llx\r\n",
                             (unsigned long long)app,
                             (unsigned long long)ui,
                             (unsigned long long)client);
                    append_log(log, line);
                }
                strncpy(last_wait_reason, reason,
                        sizeof(last_wait_reason) - 1);
                last_wait_reason[sizeof(last_wait_reason) - 1] = '\0';
                last_wait_log = now;
            }
        } else {
            last_wait_reason[0] = '\0';
        }
        Sleep(POLL_INTERVAL_MS);
    }
    if (cache) HeapFree(GetProcessHeap(), 0, cache);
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
