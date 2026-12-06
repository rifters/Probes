#include "code_memory.h"

int CodeCopy(uintptr_t address, void* output, SIZE_T length) {
    SIZE_T copied = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), (void*)address, output,
                                        length, &copied) && copied == length;
}

int CodeIsExecutable(uintptr_t address) {
    MEMORY_BASIC_INFORMATION memory;
    DWORD protection;
    if (!VirtualQuery((void*)address, &memory, sizeof(memory)) ||
        memory.State != MEM_COMMIT ||
        (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return 0;
    protection = memory.Protect & 0xff;
    return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
           protection == PAGE_EXECUTE_READWRITE ||
           protection == PAGE_EXECUTE_WRITECOPY;
}
