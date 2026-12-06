#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pattern_scan.h"

static HMODULE own_module;

struct signature {
    const char* name;
    const unsigned char* bytes;
    const char* mask;
    size_t size;
    int function_start_adjustment;
};

static const unsigned char ui_loop_hit[] = {
    0x48,0x81,0xec,0xa8,0x00,0x00,0x00,
    0x48,0x8d,0x81,0xb8,0x55,0x03,0x00
};
static const unsigned char view_init[] = {
    0x48,0x89,0x5c,0x24,0x10,0x55,0x56,0x57,0x41,0x54,0x41,0x55,
    0x41,0x56,0x41,0x57,0x48,0x83,0xec,0x60
};
static const unsigned char get_component[] = {
    0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0xd9,0xe8,0,0,0,0,
    0x48,0x8b,0xc3,0x48,0x83,0xc4,0x20,0x5b,0xc3,
    0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0x4c,0x8b,0xd1
};
static const struct signature signatures[] = {
    {"UiCommandLoop updated F4 hit (function starts 18 bytes earlier)", ui_loop_hit,
     "xxxxxxxxxxxxxx", sizeof(ui_loop_hit), -18},
    {"ViewInit (Quick Deposit reference)", view_init,
     "xxxxxxxxxxxxxxxxxxxx", sizeof(view_init), 0},
    {"GetEntityComponent", get_component,
     "xxxxxxxxxx????xxxxxxxxxxxxxxxxxxxxx", sizeof(get_component), 0}
};

static const char* const registry_system_names[] = {
    "client_cursor",
    "setup_actionbar",
    "local_player_ui_render_setup",
    "render_collection_models",
    "inventory_setup",
    "inventory_setup_init"
};

static int copy_memory(uintptr_t address, void* output, SIZE_T length) {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), (const void*)address, output,
                             length, &copied) && copied == length;
}

static void log_line(HANDLE file, const char* line) {
    DWORD written;
    if (!WriteFile(file, line, (DWORD)strlen(line), &written, NULL) ||
        written != strlen(line)) {
        OutputDebugStringA("Phase C diagnostic: failed to write log\n");
    }
}

static uintptr_t find_system_function(uintptr_t base, DWORD image_size,
                                     uintptr_t rdata, DWORD rdata_size,
                                     uintptr_t text, DWORD text_size,
                                     const char* wanted) {
    const size_t wanted_length = strlen(wanted);
    uintptr_t result = 0;
    DWORD offset;
    for (offset = 0; offset + 0x18 <= rdata_size; offset += 8) {
        uintptr_t entry = rdata + offset;
        const char* name = NULL;
        uint64_t length = 0;
        uintptr_t function = 0;
        char candidate[64];
        if (!copy_memory(entry, &name, sizeof(name)) ||
            !copy_memory(entry + 8, &length, sizeof(length)) ||
            !copy_memory(entry + 0x10, &function, sizeof(function)) ||
            length != wanted_length || length >= sizeof(candidate))
            continue;
        const uintptr_t name_address = (uintptr_t)name;
        if (length > image_size || name_address < base ||
            name_address > base + image_size - length ||
            !copy_memory(name_address, candidate, (SIZE_T)length))
            continue;
        if (memcmp(candidate, wanted, wanted_length) != 0 ||
            function < text || function >= text + text_size)
            continue;
        if (result && result != function) return 0;
        result = function;
    }
    return result;
}

static uintptr_t root_function(uintptr_t address) {
    DWORD64 image_base = 0;
    PRUNTIME_FUNCTION function =
        RtlLookupFunctionEntry((DWORD64)address, &image_base, NULL);
    RUNTIME_FUNCTION chained_records[16];
    unsigned int depth;
    if (!function) return 0;
    for (depth = 0; depth < 16; ++depth) {
        unsigned char header[4];
        const uintptr_t unwind = (uintptr_t)image_base + function->UnwindData;
        if (!copy_memory(unwind, header, sizeof(header))) return 0;
        if (!((header[0] >> 3) & UNW_FLAG_CHAININFO))
            return (uintptr_t)image_base + function->BeginAddress;
        {
            const size_t chained_offset =
                4 + (((size_t)header[2] + 1) & ~(size_t)1) * 2;
            if (!copy_memory(unwind + chained_offset, &chained_records[depth],
                             sizeof(chained_records[depth])))
                return 0;
            function = &chained_records[depth];
        }
    }
    return 0;
}

static void report_candidate_bytes(HANDLE log, DWORD text_rva,
                                   uintptr_t text_snapshot, DWORD text_size,
                                   DWORD call_offset, unsigned int system_index) {
    char line[256];
    char bytes[96];
    const DWORD context_start = call_offset >= 8 ? call_offset - 8 : 0;
    const DWORD context_end =
        call_offset + 16 < text_size ? call_offset + 16 : text_size;
    DWORD cursor;
    size_t written = 0;
    for (cursor = context_start; cursor < context_end; ++cursor) {
        const int n = snprintf(bytes + written, sizeof(bytes) - written,
                               "%s%02X", cursor == context_start ? "" : " ",
                               ((const unsigned char*)text_snapshot)[cursor]);
        if (n < 0 || (size_t)n >= sizeof(bytes) - written) break;
        written += (size_t)n;
    }
    snprintf(line, sizeof(line),
             "Candidate %s: RVA 0x%08lx; E8-byte offset %lu in context; bytes: %s\r\n",
             registry_system_names[system_index],
             (unsigned long)(text_rva + call_offset),
             (unsigned long)(call_offset - context_start), bytes);
    log_line(log, line);
}

static void report_registry_systems(HANDLE log, uintptr_t base, DWORD image_size,
                                    uintptr_t text_snapshot, uintptr_t text_address,
                                    DWORD text_size,
                                    uintptr_t rdata, DWORD rdata_size,
                                    uintptr_t view_init) {
    char line[256];
    uintptr_t systems[sizeof(registry_system_names) /
                      sizeof(registry_system_names[0])] = {};
    unsigned int counts[sizeof(registry_system_names) /
                        sizeof(registry_system_names[0])] = {};
    unsigned int system_index;
    unsigned int total = 0;
    for (system_index = 0;
         system_index < sizeof(registry_system_names) / sizeof(registry_system_names[0]);
         ++system_index) {
        const char* name = registry_system_names[system_index];
        systems[system_index] = find_system_function(
            base, image_size, rdata, rdata_size, text_address, text_size, name);
        if (!systems[system_index]) {
            snprintf(line, sizeof(line), "ECS system %s: missing or ambiguous\r\n", name);
            log_line(log, line);
            continue;
        }
        snprintf(line, sizeof(line),
                 "ECS system %s: address RVA 0x%08lx\r\n",
                 name, (unsigned long)(systems[system_index] - base));
        log_line(log, line);
    }

    log_line(log, "ViewInit E8-byte matches grouped by unwind-chain root; candidates, not decoded calls:\r\n");
    for (DWORD offset = 0; offset + 5 <= text_size; ++offset) {
        int32_t displacement;
        uintptr_t target, root;
        if (((unsigned char*)text_snapshot)[offset] != 0xe8) continue;
        memcpy(&displacement, (unsigned char*)text_snapshot + offset + 1,
               sizeof(displacement));
        target = text_address + offset + 5 + (intptr_t)displacement;
        if (target != view_init) continue;
        root = root_function(text_address + offset);
        for (system_index = 0;
             system_index < sizeof(systems) / sizeof(systems[0]);
             ++system_index) {
            if (systems[system_index] && root == systems[system_index]) {
                ++counts[system_index];
                report_candidate_bytes(log, (DWORD)(text_address - base),
                                       text_snapshot, text_size,
                                       offset, system_index);
                break;
            }
        }
    }
    for (system_index = 0;
         system_index < sizeof(counts) / sizeof(counts[0]);
         ++system_index) {
        snprintf(line, sizeof(line), "  %s: %u candidate byte matches\r\n",
                 registry_system_names[system_index], counts[system_index]);
        log_line(log, line);
        total += counts[system_index];
    }
    snprintf(line, sizeof(line), "Total candidates in six unwind-chain roots: %u\r\n",
             total);
    log_line(log, line);
}

static void report_ui_loop_callers(HANDLE log, uintptr_t base,
                                   uintptr_t text_snapshot,
                                   uintptr_t text_address, DWORD text_size,
                                   uintptr_t ui_command_loop) {
    char line[256];
    unsigned int count = 0;
    log_line(log, "UiCommandLoop E8-byte target matches; candidates only, not decoded calls:\r\n");
    for (DWORD offset = 0; offset + 5 <= text_size; ++offset) {
        int32_t displacement;
        uintptr_t target, root;
        DWORD context_start, context_end, cursor;
        char bytes[96];
        size_t written = 0;
        if (((const unsigned char*)text_snapshot)[offset] != 0xe8) continue;
        memcpy(&displacement, (const unsigned char*)text_snapshot + offset + 1,
               sizeof(displacement));
        target = text_address + offset + 5 + (intptr_t)displacement;
        if (target != ui_command_loop) continue;
        root = root_function(text_address + offset);
        context_start = offset >= 8 ? offset - 8 : 0;
        context_end = offset + 16 < text_size ? offset + 16 : text_size;
        for (cursor = context_start; cursor < context_end; ++cursor) {
            const int n = snprintf(bytes + written, sizeof(bytes) - written,
                                   "%s%02X",
                                   cursor == context_start ? "" : " ",
                                   ((const unsigned char*)text_snapshot)[cursor]);
            if (n < 0 || (size_t)n >= sizeof(bytes) - written) break;
            written += (size_t)n;
        }
        snprintf(line, sizeof(line),
                 "  candidate callsite RVA 0x%08lx; containing root RVA 0x%08lx; bytes: %s\r\n",
                 (unsigned long)(text_address + offset - base),
                 (unsigned long)(root ? root - base : 0), bytes);
        log_line(log, line);
        ++count;
    }
    snprintf(line, sizeof(line), "UiCommandLoop target byte candidates: %u\r\n", count);
    log_line(log, line);
}

static DWORD WINAPI run_diagnostic(void* unused) {
    WCHAR path[32768];
    DWORD length;
    HANDLE log;
    HMODULE game = GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    IMAGE_SECTION_HEADER section;
    unsigned char* text = NULL;
    uintptr_t base = (uintptr_t)game;
    uintptr_t sections;
    DWORD text_rva = 0;
    DWORD text_size = 0;
    DWORD rdata_rva = 0;
    DWORD rdata_size = 0;
    uintptr_t view_init_address = 0;
    uintptr_t ui_command_loop_address = 0;
    char line[256];
    unsigned int i;
    (void)unused;

    length = GetModuleFileNameW(own_module, path, (DWORD)(sizeof(path) / sizeof(path[0])));
    if (!length || length >= sizeof(path) / sizeof(path[0])) {
        OutputDebugStringA("Phase C diagnostic: DLL path unavailable\n");
        return 1;
    }
    while (length && path[length - 1] != L'\\' && path[length - 1] != L'/') --length;
    if (!length || length + 23 >= sizeof(path) / sizeof(path[0])) {
        OutputDebugStringA("Phase C diagnostic: invalid DLL directory\n");
        return 1;
    }
    wcscpy(path + length, L"phase-c-diagnostic.log");
    log = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL, NULL);
    if (log == INVALID_HANDLE_VALUE) {
        OutputDebugStringA("Phase C diagnostic: cannot open log\n");
        return 1;
    }
    log_line(log, "Phase C diagnostic 0.1.7\r\n");
    log_line(log, "Read-only scan; no hooks, chest reads, or game writes.\r\n");

    if (!game || !copy_memory(base, &dos, sizeof(dos)) ||
        dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        dos.e_lfanew > 0x100000 ||
        !copy_memory(base + (uintptr_t)dos.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.NumberOfSections > 96 ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64)) {
        log_line(log, "ERROR: could not read valid AMD64 game PE headers.\r\n");
        CloseHandle(log);
        return 1;
    }

    snprintf(line, sizeof(line), "PE timestamp: %lu; image size: %lu\r\n",
             (unsigned long)nt.FileHeader.TimeDateStamp,
             (unsigned long)nt.OptionalHeader.SizeOfImage);
    log_line(log, line);
    sections = base + (uintptr_t)dos.e_lfanew + sizeof(DWORD) +
               sizeof(IMAGE_FILE_HEADER) + nt.FileHeader.SizeOfOptionalHeader;
    for (i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
        if (!copy_memory(sections + i * sizeof(section), &section, sizeof(section))) {
            log_line(log, "ERROR: could not read section header.\r\n");
            CloseHandle(log);
            return 1;
        }
        if (memcmp(section.Name, ".text\0\0\0", 8) == 0) {
            text_rva = section.VirtualAddress;
            text_size = section.Misc.VirtualSize;
        } else if (memcmp(section.Name, ".rdata\0\0", 8) == 0) {
            rdata_rva = section.VirtualAddress;
            rdata_size = section.Misc.VirtualSize;
        }
    }
    if (!text_size || text_size > 128u * 1024u * 1024u ||
        text_rva >= nt.OptionalHeader.SizeOfImage ||
        text_size > nt.OptionalHeader.SizeOfImage - text_rva) {
        log_line(log, "ERROR: invalid or missing .text section.\r\n");
        CloseHandle(log);
        return 1;
    }
    if (!rdata_size || rdata_rva >= nt.OptionalHeader.SizeOfImage ||
        rdata_size > nt.OptionalHeader.SizeOfImage - rdata_rva) {
        log_line(log, "ERROR: invalid or missing .rdata section.\r\n");
        CloseHandle(log);
        return 1;
    }
    text = (unsigned char*)HeapAlloc(GetProcessHeap(), 0, text_size);
    if (!text || !copy_memory(base + text_rva, text, text_size)) {
        log_line(log, "ERROR: could not copy the game's .text section.\r\n");
        if (text) HeapFree(GetProcessHeap(), 0, text);
        CloseHandle(log);
        return 1;
    }
    for (i = 0; i < sizeof(signatures) / sizeof(signatures[0]); ++i) {
        const struct signature* sig = &signatures[i];
        struct PatternMatches matches;
        if (strlen(sig->mask) != sig->size) {
            log_line(log, "ERROR: internal signature mask length mismatch.\r\n");
            continue;
        }
        matches = FindPattern(text, text_size, sig->bytes, sig->mask, sig->size);
        if (matches.count == 1) {
            const long hit_rva = (long)text_rva + (long)matches.first_offset;
            const long start_rva = hit_rva + sig->function_start_adjustment;
            snprintf(line, sizeof(line),
                     "%s: unique; hit RVA 0x%08lx; function RVA 0x%08lx\r\n",
                     sig->name, (unsigned long)hit_rva, (unsigned long)start_rva);
            if (i == 0)
                ui_command_loop_address = base + (uintptr_t)start_rva;
            else if (i == 1)
                view_init_address = base + (uintptr_t)start_rva;
        } else {
            snprintf(line, sizeof(line), "%s: %llu matches; unavailable or ambiguous\r\n",
                     sig->name, (unsigned long long)matches.count);
        }
        log_line(log, line);
    }
    if (ui_command_loop_address)
        report_ui_loop_callers(log, base, (uintptr_t)text,
                               base + text_rva, text_size,
                               ui_command_loop_address);
    else
        log_line(log, "Cannot inspect UiCommandLoop call sites: function was not unique.\r\n");
    if (view_init_address)
        report_registry_systems(log, base, nt.OptionalHeader.SizeOfImage,
                                (uintptr_t)text, base + text_rva, text_size,
                                base + rdata_rva, rdata_size, view_init_address);
    else
        log_line(log, "Cannot inspect ECS call sites: ViewInit was not unique.\r\n");
    log_line(log, "Missing signatures may already be patched by another mod.\r\n");
    HeapFree(GetProcessHeap(), 0, text);
    CloseHandle(log);
    return 0;
}

__declspec(dllexport) const char* PhaseCDiagnosticVersion(void) {
    return "0.1.7";
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE worker;
        own_module = module;
        DisableThreadLibraryCalls(module);
        worker = CreateThread(NULL, 0, run_diagnostic, NULL, 0, NULL);
        if (!worker) return FALSE;
        CloseHandle(worker);
    }
    return TRUE;
}
