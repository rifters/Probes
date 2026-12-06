#include "client_chain.h"

const char* ResolveClientFromApp(ClientChainRead read, uintptr_t app,
                                 uintptr_t* ui, uintptr_t* client) {
    *ui = 0;
    *client = 0;
    if (app > UINTPTR_MAX - 0x358e0u)
        return "app+0x358e0 address overflow";
    if (!read(app + 0x358e0u, ui, sizeof(*ui)))
        return "app+0x358e0 UI pointer unreadable";
    if (!*ui) return "app+0x358e0 UI pointer is null";
    if (*ui > UINTPTR_MAX - 0x1b8u)
        return "UI+0x1b8 address overflow";
    if (!read(*ui + 0x1b8u, client, sizeof(*client)))
        return "UI+0x1b8 client pointer unreadable";
    if (!*client) return "UI+0x1b8 client pointer is null";
    return NULL;
}
