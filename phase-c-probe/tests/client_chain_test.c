#include "../src/client_chain.h"

#include <assert.h>
#include <string.h>

static uintptr_t app = 0x100000;
static uintptr_t ui_value = 0x200000;
static uintptr_t client_value = 0x300000;
static uintptr_t unreadable;

static int read_fake(uintptr_t address, void* output, size_t length) {
    uintptr_t value;
    if (length != sizeof(value) || address == unreadable) return 0;
    if (address == app + 0x358e0u) value = ui_value;
    else if (address == ui_value + 0x1b8u) value = client_value;
    else return 0;
    memcpy(output, &value, length);
    return 1;
}

int main(void) {
    uintptr_t ui, client;
    const char* error;
    error = ResolveClientFromApp(read_fake, app, &ui, &client);
    assert(!error && ui == ui_value && client == client_value);

    unreadable = app + 0x358e0u;
    error = ResolveClientFromApp(read_fake, app, &ui, &client);
    assert(error && strstr(error, "app+0x358e0") && strstr(error, "unreadable"));
    unreadable = 0;
    ui_value = 0;
    error = ResolveClientFromApp(read_fake, app, &ui, &client);
    assert(error && strstr(error, "app+0x358e0") && strstr(error, "null"));
    ui_value = 0x200000;

    unreadable = ui_value + 0x1b8u;
    error = ResolveClientFromApp(read_fake, app, &ui, &client);
    assert(error && strstr(error, "UI+0x1b8") && strstr(error, "unreadable"));
    unreadable = 0;
    client_value = 0;
    error = ResolveClientFromApp(read_fake, app, &ui, &client);
    assert(error && strstr(error, "UI+0x1b8") && strstr(error, "null"));

    ui_value = UINTPTR_MAX - 0x1b7u;
    error = ResolveClientFromApp(read_fake, app, &ui, &client);
    assert(error && strstr(error, "UI+0x1b8") && strstr(error, "overflow"));
    error = ResolveClientFromApp(read_fake, UINTPTR_MAX - 0x358dfu,
                                 &ui, &client);
    assert(error && strstr(error, "overflow") && ui == 0 && client == 0);
    return 0;
}
