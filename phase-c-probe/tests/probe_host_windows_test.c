/* Simulated host for the probe DLL built with -DPHASE_C_TEST_HOST. It lays out
   app -> ui -> client -> string store the way the probe expects, calls a
   generated "UiCommandLoop" like a game frame would, then checks the probe's
   log. Usage: probe_host_test.exe <probe-test.dll> clean|chained|unknown */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*LoopFn)(void*);

static const unsigned char loop_code[] = {
    0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
    0x48,0x89,0xc8,0x41,0x5f,0x41,0x5e,0x41,0x5d,0x41,0x5c,
    0x5f,0x5e,0x5b,0x5d,0xc3
};

static unsigned int other_mod_calls;
static void other_mod_hook(void* app) {
    (void)app;
    ++other_mod_calls;
}

static void put(unsigned char* base, size_t offset, uint64_t value) {
    memcpy(base + offset, &value, sizeof(value));
}

static unsigned char* make_entry(const char* text) {
    unsigned char* entry = calloc(1, 0x28);
    put(entry, 0x18, (uint64_t)(uintptr_t)text);
    put(entry, 0x20, strlen(text));
    return entry;
}

static void frames(unsigned char* code, void* app, unsigned int milliseconds) {
    const DWORD end = GetTickCount() + milliseconds;
    while ((int)(end - GetTickCount()) > 0) {
        ((LoopFn)code)(app);
        Sleep(10);
    }
}

static char* read_log(void) {
    static char text[65536];
    FILE* file = fopen("phase-c-nameprobe.log", "rb");
    size_t size;
    if (!file) return NULL;
    size = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[size] = '\0';
    return text;
}

static int failures;
static const char* expect_after(const char* log, const char* from, const char* needle) {
    const char* found = from ? strstr(from, needle) : NULL;
    if (!found) {
        printf("MISSING (or out of order): %s\n", needle);
        ++failures;
        return from;
    }
    (void)log;
    return found;
}
static void expect_absent(const char* log, const char* needle) {
    if (strstr(log, needle)) {
        printf("UNEXPECTED: %s\n", needle);
        ++failures;
    }
}

int main(int argc, char** argv) {
    unsigned char *code, *app, *ui, *client, *store;
    uint64_t used8 = 0, used16 = 0;
    uint64_t keys8[8] = {0}, keys16[16] = {0};
    uint64_t entries8[8] = {0}, entries16[16] = {0};
    char target[32];
    const char* mode = argc > 2 ? argv[2] : "";
    const char* cursor;
    char* log;

    if (argc < 3) return 2;
    code = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    app = VirtualAlloc(NULL, 0x36000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    ui = calloc(1, 0x200);
    client = calloc(1, 0x100);
    store = calloc(1, 0x200);
    if (!code || !app || !ui || !client || !store) return 2;
    memcpy(code, loop_code, sizeof(loop_code));

    if (!strcmp(mode, "chained")) { /* another mod already hooked the entry */
        const uint64_t destination = (uint64_t)(uintptr_t)&other_mod_hook;
        memset(code, 0x90, 13);
        code[0] = 0x48; code[1] = 0xb8; code[10] = 0xff; code[11] = 0xe0;
        memcpy(code + 2, &destination, sizeof(destination));
    } else if (!strcmp(mode, "unknown")) {
        memset(code, 0xcc, 16);
    }
    FlushInstructionCache(GetCurrentProcess(), code, 4096);

    keys8[1] = 1001; entries8[1] = (uint64_t)(uintptr_t)make_entry("Wood Logs");
    keys8[5] = 1002; entries8[5] = (uint64_t)(uintptr_t)make_entry("Stone");
    used8 = (1u << 1) | (1u << 5);
    put(store, 0x198, (uint64_t)(uintptr_t)&used8);
    put(store, 0x1a0, 8);
    put(store, 0x1b8, (uint64_t)(uintptr_t)keys8);
    put(store, 0x1d0, (uint64_t)(uintptr_t)entries8);
    put(client, 0xf0, (uint64_t)(uintptr_t)store);
    put(app, 0x358e0, (uint64_t)(uintptr_t)ui);
    /* ui + 0x1b8 stays null at first, like before a world is loaded */

    snprintf(target, sizeof(target), "%llx", (unsigned long long)(uintptr_t)code);
    SetEnvironmentVariableA("PHASE_C_TEST_TARGET", target);
    DeleteFileA("phase-c-nameprobe.log");
    if (!LoadLibraryA(argv[1])) {
        printf("could not load %s (%lu)\n", argv[1], GetLastError());
        return 2;
    }

    if (!strcmp(mode, "unknown")) {
        Sleep(1500);
        log = read_log();
        if (!log) { printf("no log\n"); return 1; }
        puts(log);
        cursor = expect_after(log, log, "[entry] state=unknown bytes; bytes=CC CC");
        expect_after(log, cursor, "[error] hook not installed: UiCommandLoop entry bytes are not recognized");
        expect_absent(log, "[hook] installed");
        if (code[0] != 0xcc || code[15] != 0xcc) { printf("entry was modified\n"); ++failures; }
        printf(failures ? "FAILED\n" : "probe host test passed (unknown)\n");
        return failures ? 1 : 0;
    }

    Sleep(1500);                    /* hook installed, nothing calls it yet */
    frames(code, app, 1500);        /* frames run, no client yet */
    put(ui, 0x1b8, (uint64_t)(uintptr_t)client);
    frames(code, app, 1500);        /* client appears: baseline */
    keys8[3] = 2001; entries8[3] = (uint64_t)(uintptr_t)make_entry("PC NAME PROBE 3");
    used8 |= 1u << 3;               /* a chest gets a new name */
    {
        unsigned char* renamed = (unsigned char*)(uintptr_t)entries8[5];
        static const char text[] = "Stone and Flint";
        put(renamed, 0x18, (uint64_t)(uintptr_t)text);
        put(renamed, 0x20, sizeof(text) - 1);
    }
    frames(code, app, 1500);
    /* the map grows and every entry moves to another slot */
    keys16[9] = 1001;  entries16[9] = entries8[1];
    keys16[2] = 1002;  entries16[2] = entries8[5];
    keys16[14] = 2001; entries16[14] = entries8[3];
    keys16[0] = 2002;  entries16[0] = (uint64_t)(uintptr_t)make_entry("After Rehash");
    used16 = (1u << 9) | (1u << 2) | (1u << 14) | 1u;
    put(store, 0x198, (uint64_t)(uintptr_t)&used16);
    put(store, 0x1b8, (uint64_t)(uintptr_t)keys16);
    put(store, 0x1d0, (uint64_t)(uintptr_t)entries16);
    put(store, 0x1a0, 16);
    frames(code, app, 1500);

    log = read_log();
    if (!log) { printf("no log\n"); return 1; }
    puts(log);
    cursor = log;
    if (!strcmp(mode, "chained")) {
        cursor = expect_after(log, cursor, "[entry] state=existing hook (mov rax, imm64; jmp rax)");
        cursor = expect_after(log, cursor, "[entry] existing hook leads to 0x");
        if (!other_mod_calls) { printf("the other mod's hook stopped being called\n"); ++failures; }
        printf("other mod's hook was still called %u times\n", other_mod_calls);
    } else {
        cursor = expect_after(log, cursor, "[entry] state=original prologue; bytes=40 55 53 56 57 41 54 41 55 41 56 41 57");
    }
    cursor = expect_after(log, cursor, "[hook] installed at UiCommandLoop entry; bytes now=E9 ");
    cursor = expect_after(log, cursor, "[wait] hook is installed but UiCommandLoop has not been called yet");
    cursor = expect_after(log, cursor, "[callback] first UiCommandLoop call seen");
    cursor = expect_after(log, cursor, "[wait] UI+0x1b8 client pointer is null");
    cursor = expect_after(log, cursor, "[chain] app=0x");
    cursor = expect_after(log, cursor, "[client] ready app=0x");
    cursor = expect_after(log, cursor, "[store] ready store(client+0xf0)=0x");
    cursor = expect_after(log, cursor, "[baseline] id=1001 length=9 text=Wood Logs");
    cursor = expect_after(log, cursor, "[baseline] id=1002 length=5 text=Stone");
    cursor = expect_after(log, cursor, "[store] baseline done; occupied=2 readable=2 listed=2");
    cursor = expect_after(log, cursor, "[new] id=2001 length=15 text=PC NAME PROBE 3");
    cursor = expect_after(log, cursor, "[changed] id=1002 length=15 text=Stone and Flint");
    cursor = expect_after(log, cursor, "[store] capacity changed 8 -> 16");
    cursor = expect_after(log, cursor, "[new] id=2002 length=12 text=After Rehash");
    expect_after(log, log, "[live] callbacks=");
    expect_after(log, cursor, "occupied=4 readable=4 new_or_changed=3");
    expect_absent(log, "[new] id=1001");
    expect_absent(log, "[error]");
    expect_absent(log, "[warning]");
    printf(failures ? "FAILED\n" : "probe host test passed (%s)\n", mode);
    return failures ? 1 : 0;
}
