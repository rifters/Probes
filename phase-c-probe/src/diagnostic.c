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
    log_line(log, "Phase C diagnostic 0.1.1\r\n");
    log_line(log, "Read-only signature scan; no hooks, chest reads, or game writes.\r\n");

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
            break;
        }
    }
    if (!text_size || text_size > 128u * 1024u * 1024u ||
        text_rva >= nt.OptionalHeader.SizeOfImage ||
        text_size > nt.OptionalHeader.SizeOfImage - text_rva) {
        log_line(log, "ERROR: invalid or missing .text section.\r\n");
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
        } else {
            snprintf(line, sizeof(line), "%s: %llu matches; unavailable or ambiguous\r\n",
                     sig->name, (unsigned long long)matches.count);
        }
        log_line(log, line);
    }
    log_line(log, "Missing signatures may already be patched by another mod.\r\n");
    HeapFree(GetProcessHeap(), 0, text);
    CloseHandle(log);
    return 0;
}

__declspec(dllexport) const char* PhaseCDiagnosticVersion(void) {
    return "0.1.1";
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
