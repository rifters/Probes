/* Runs on Windows (or Wine): a guarded call that faults must fail cleanly. */
#include "../src/fault_guard.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("FAILED line %d: %s\n", __LINE__, #condition); \
            exit(1); \
        } \
    } while (0)

static volatile uintptr_t sink;
static volatile uintptr_t bad_address = 8; /* unmapped */

static uintptr_t add4(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) {
    return a + b * 3 + c * 5 + d * 7;
}

static uintptr_t write_bad(uintptr_t address, uintptr_t b, uintptr_t c, uintptr_t d) {
    (void)b; (void)c; (void)d;
    *(volatile uintptr_t*)address = 1; /* faults for an unmapped address */
    return 99;
}

/* Faults a few frames down, with locals alive in every frame. */
static uintptr_t __attribute__((noinline)) deep(uintptr_t depth, uintptr_t b,
                                                uintptr_t c, uintptr_t d) {
    volatile uintptr_t local[8];
    local[depth & 7] = depth + b + c + d;
    if (!depth) return *(volatile uintptr_t*)bad_address;
    return deep(depth - 1, b, c, d) + local[depth & 7];
}

int main(void) {
    uintptr_t result = 123, total = 0, expected = 0;
    unsigned i;

    CHECK(!FaultGuardCall4((uintptr_t)&add4, 1, 2, 3, 4, &result)); /* not installed */
    CHECK(FaultGuardInstall());

    CHECK(FaultGuardCall4((uintptr_t)&add4, 1, 2, 3, 4, &result));
    CHECK(result == 1 + 6 + 15 + 28);
    CHECK(!FaultGuardCall4((uintptr_t)&write_bad, 0, 0, 0, 0, &result));
    CHECK(result == 0 && FaultGuardFaults() == 1);
    CHECK(!FaultGuardCall4((uintptr_t)&deep, 6, 1, 2, 3, &result));
    CHECK(FaultGuardFaults() == 2);
    CHECK(!FaultGuardCall4(0x10, 0, 0, 0, 0, &result)); /* jump to unmapped code */
    CHECK(FaultGuardFaults() == 3);

    /* Values held in registers across guarded calls must survive a fault. */
    for (i = 0; i < 20000; ++i) {
        const uintptr_t a = i, b = i ^ 0x55u, c = i * 3u, d = i + 7u;
        if (i % 3 == 0) {
            CHECK(!FaultGuardCall4((uintptr_t)&write_bad, 0, b, c, d, &result));
            CHECK(result == 0);
        } else {
            CHECK(FaultGuardCall4((uintptr_t)&add4, a, b, c, d, &result));
            total += result;
            expected += a + b * 3 + c * 5 + d * 7;
        }
        sink = a + b + c + d;
    }
    CHECK(total == expected);
    CHECK(FaultGuardFaults() == 3 + 6667);
    printf("fault guard tests passed (%ld faults recovered)\n", FaultGuardFaults());
    return 0;
}
