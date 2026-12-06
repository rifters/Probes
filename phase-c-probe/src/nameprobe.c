#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static HMODULE own_module;
static volatile LONG stop_requested;

#define MAX_CAPACITY 65536u
#define MAX_TEXT_LENGTH 4096u
#define POLL_INTERVAL_MS 2000u

struct slot_cache {
    uint64_t id;
    uintptr_t entry;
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

static const char* resolve_client(uintptr_t image_base, uintptr_t* client) {
    uintptr_t root, ui;
    if (image_base > UINTPTR_MAX - 0x0287b4c8u)
        return "G slot address overflow";
    const uintptr_t root_slot = image_base + 0x0287b4c8u;
    if (!read_memory(root_slot, &root, sizeof(root)))
        return "G slot unreadable";
    if (!root) return "G global is null";
    if (root > UINTPTR_MAX - 0xd0) return "G+0xd0 address overflow";
    if (!read_memory(root + 0xd0, &ui, sizeof(ui)))
        return "G+0xd0 unreadable";
    if (!ui) return "G+0xd0 UI pointer is null";
    if (ui > UINTPTR_MAX - 0x38) return "UI+0x38 address overflow";
    if (!read_memory(ui + 0x38, client, sizeof(*client)))
        return "UI+0x38 unreadable";
    if (!*client) return "UI+0x38 client pointer is null";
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
        char text[MAX_TEXT_LENGTH + 1];
        uint64_t text_length;
        const int occupied =
            (used_words[i >> 6] & (UINT64_C(1) << (i & 63))) != 0;
        if (!occupied) {
            (*cache)[i].id = 0;
            (*cache)[i].entry = 0;
            continue;
        }
        ++occupied_count;
        entry = entry_values[i];
        id = key_values[i];
        if (!entry || !id) continue;
        if ((*cache)[i].id == id && (*cache)[i].entry == entry) continue;
        if (!read_entry(entry, text, sizeof(text), &text_length))
            continue;
        if (*initialized)
            emit_entry(log, id, text_length, text, "new-or-changed");
        (*cache)[i].id = id;
        (*cache)[i].entry = entry;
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
    int initialized = 0;
    DWORD last_wait_log = 0;
    char last_wait_reason[128] = "";
    (void)unused;
    if (log == INVALID_HANDLE_VALUE) return 1;

    append_log(log, "Phase C hookless name probe 0.1.1\r\n");
    append_log(log, "Reads only the UI-client custom string store; no hooks or writes.\r\n");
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
        if (nt.FileHeader.TimeDateStamp != 1796228141u) {
            append_log(log, "[error] expected build 1317040 timestamp; probe stopped\r\n");
            CloseHandle(log);
            return 1;
        }
    }

    while (InterlockedCompareExchange(&stop_requested, 0, 0) == 0) {
        uintptr_t client = 0;
        const char* reason = resolve_client(image_base, &client);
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
    return "0.1.1";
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
