#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <ctime>
#include <string>
#include <cstring>

namespace {
constexpr std::uint64_t kAppUiOffset = 0x352a0;
constexpr std::uint64_t kUiClientOffset = 0x1b8;
constexpr std::uint64_t kStringStoreOffset = 0xf0;
constexpr std::uint64_t kStoreUsedOffset = 0x198;
constexpr std::uint64_t kStoreCapacityOffset = 0x1a0;
constexpr std::uint64_t kStoreKeysOffset = 0x1b8;
constexpr std::uint64_t kStoreEntriesOffset = 0x1d0;
constexpr std::uint64_t kEntryTextOffset = 0x18;
constexpr std::uint64_t kEntryLengthOffset = 0x20;

constexpr std::uint32_t kMaxCapacity = 0x10000;
constexpr std::uint32_t kMaxTextLength = 4096;

HINSTANCE g_module = nullptr;
HINSTANCE g_gameModule = nullptr;
HANDLE g_thread = nullptr;
volatile bool g_stop = false;
void* g_app = nullptr;
using UiCommandLoopFn = void (*)(void*);
UiCommandLoopFn g_originalUiCommandLoop = nullptr;

bool findUiCommandLoop(void** outAddress) {
    g_gameModule = GetModuleHandleA(nullptr);
    if (!g_gameModule) return false;
    const std::uint8_t* base = reinterpret_cast<const std::uint8_t*>(g_gameModule);
    const std::uint32_t peOffset =
        *reinterpret_cast<const std::uint32_t*>(base + 0x3c);
    const std::uint8_t* pe = base + peOffset;
    if (std::memcmp(pe, "PE\0\0", 4) != 0) return false;

    const std::uint16_t sections =
        *reinterpret_cast<const std::uint16_t*>(pe + 6);
    const std::uint16_t optionalSize =
        *reinterpret_cast<const std::uint16_t*>(pe + 20);
    const std::uint8_t* section = pe + 24 + optionalSize;
    for (std::uint16_t i = 0; i < sections; ++i) {
        const std::uint8_t* entry = section + i * 40;
        char name[9]{};
        std::memcpy(name, entry, 8);
        if (std::strcmp(name, ".text") != 0) continue;

        const std::uint32_t virtualAddress =
            *reinterpret_cast<const std::uint32_t*>(entry + 12);
        const std::uint32_t virtualSize =
            *reinterpret_cast<const std::uint32_t*>(entry + 16);
        const std::uint8_t* start = base + virtualAddress;

        static const std::uint8_t pattern[] = {
            0x40,0x53,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,
            0x48,0x81,0xec,0x98,0x00,0x00,0x00,
            0x48,0x8d,0x81,0x78,0x4f,0x03,0x00
        };
        for (std::uint32_t offset = 0; offset + sizeof(pattern) <= virtualSize; ++offset) {
            if (std::memcmp(start + offset, pattern, sizeof(pattern)) == 0) {
                *outAddress = const_cast<std::uint8_t*>(start + offset);
                return true;
            }
        }
    }
    return false;
}

template<class T>
T safeRead(T* address) {
    T value{};
    if (!address) return value;
    __try {
        value = *address;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return T{};
    }
    return value;
}

std::string moduleDir() {
    char path[MAX_PATH]{};
    GetModuleFileNameA(g_module, path, MAX_PATH);
    const char* slash = std::strrchr(path, '\\');
    if (slash) *const_cast<char*>(slash) = '\0';
    return path;
}

FILE* openLog() {
    const std::string path = moduleDir() + "\\phase-c-nameprobe.log";
    return std::fopen(path.c_str(), "ab");
}

void* getApp() {
    // The UiCommandLoop hook sets g_app before calling the original.
    return g_app;
}

void* getClientFromApp(void* app) {
    if (!app) return nullptr;
    __try {
        auto ui = *reinterpret_cast<void**>(static_cast<std::uint8_t*>(app) + kAppUiOffset);
        if (!ui) return nullptr;
        return *reinterpret_cast<void**>(static_cast<std::uint8_t*>(ui) + kUiClientOffset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void dumpStore() {
    void* app = getApp();
    void* client = getClientFromApp(app);
    if (!client) return;

    __try {
        auto store = *reinterpret_cast<std::uint8_t**>(
            static_cast<std::uint8_t*>(client) + kStringStoreOffset);
        if (!store) return;

        auto capacity = *reinterpret_cast<std::uint64_t*>(store + kStoreCapacityOffset);
        if (!capacity || capacity > kMaxCapacity) return;

        auto used = *reinterpret_cast<std::uint64_t**>(store + kStoreUsedOffset);
        auto keys = *reinterpret_cast<std::uint64_t**>(store + kStoreKeysOffset);
        auto entries = *reinterpret_cast<std::uint8_t***>(store + kStoreEntriesOffset);
        if (!used || !keys || !entries) return;

        FILE* log = openLog();
        if (!log) return;
        std::fprintf(log, "[phase-c] store dump capacity=%llu\n",
                     static_cast<unsigned long long>(capacity));

        for (std::uint64_t i = 0; i < capacity; ++i) {
            if (!(used[i >> 6] & (std::uint64_t{1} << (i & 63)))) continue;
            const std::uint64_t id = keys[i];
            std::uint8_t* entry = entries[i];
            if (!entry) continue;

            const auto length = *reinterpret_cast<std::uint64_t*>(entry + kEntryLengthOffset);
            const auto textAddress = *reinterpret_cast<const std::uint8_t**>(entry + kEntryTextOffset);
            if (!length || length > kMaxTextLength || !textAddress) continue;

            std::string text(reinterpret_cast<const char*>(textAddress),
                             static_cast<size_t>(length));
            for (char& ch : text) {
                if (ch == '\r' || ch == '\n') ch = ' ';
            }
            std::fprintf(log, "id=%llu length=%llu text=%s\n",
                         static_cast<unsigned long long>(id),
                         static_cast<unsigned long long>(length),
                         text.c_str());
        }
        std::fclose(log);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

DWORD WINAPI worker(LPVOID) {
    while (!g_stop) {
        dumpStore();
        Sleep(5000);
    }
    return 0;
}

void writeJump(std::uint8_t* destination, void* target) {
    DWORD oldProtect = 0;
    VirtualProtect(destination, 13, PAGE_EXECUTE_READWRITE, &oldProtect);
    destination[0] = 0x48;
    destination[1] = 0xb8;
    std::memcpy(destination + 2, &target, sizeof(target));
    destination[10] = 0xff;
    destination[11] = 0xe0;
    destination[12] = 0x90;
    FlushInstructionCache(GetCurrentProcess(), destination, 13);
    VirtualProtect(destination, 13, oldProtect, &oldProtect);
}

std::uint8_t* makeTrampoline(std::uint8_t* original, std::uint32_t copiedLength) {
    std::uint8_t* trampoline =
        static_cast<std::uint8_t*>(VirtualAlloc(
            nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!trampoline) return nullptr;
    std::memcpy(trampoline, original, copiedLength);

    // MOV RAX, original + copiedLength
    trampoline[copiedLength] = 0x48;
    trampoline[copiedLength + 1] = 0xb8;
    *reinterpret_cast<std::uint64_t*>(trampoline + copiedLength + 2) =
        reinterpret_cast<std::uint64_t>(original + copiedLength);
    // JMP RAX
    trampoline[copiedLength + 10] = 0xff;
    trampoline[copiedLength + 11] = 0xe0;
    DWORD oldProtect = 0;
    VirtualProtect(trampoline, 32, PAGE_EXECUTE_READ, &oldProtect);
    return trampoline;
}

void UiCommandLoopHook(void* app) {
    g_app = app;
    if (g_originalUiCommandLoop) g_originalUiCommandLoop(app);
}

bool installUiHook() {
    void* address = nullptr;
    if (!findUiCommandLoop(&address)) return false;

    g_originalUiCommandLoop =
        reinterpret_cast<UiCommandLoopFn>(makeTrampoline(
            static_cast<std::uint8_t*>(address), 13));
    if (!g_originalUiCommandLoop) return false;

    writeJump(static_cast<std::uint8_t*>(address),
              reinterpret_cast<void*>(&UiCommandLoopHook));
    return true;
}
} // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);

        FILE* log = openLog();
        if (log) {
            char path[MAX_PATH]{};
            GetModuleFileNameA(nullptr, path, MAX_PATH);
            std::fprintf(log,
                         "[Phase C name probe] read-only | process=%s | start\n",
                         path);
            std::fclose(log);
        }

        if (installUiHook()) {
            g_thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
        } else {
            FILE* failure = openLog();
            if (failure) {
                std::fprintf(failure,
                             "[Phase C name probe] UiCommandLoop signature not found\n");
                std::fclose(failure);
            }
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stop = true;
        if (g_thread) {
            WaitForSingleObject(g_thread, 1000);
            CloseHandle(g_thread);
        }
    }
    return TRUE;
}

extern "C" __declspec(dllexport) const char* PhaseCNameProbeVersion() {
    return "PhaseCNameProbe 0.1.0";
}
