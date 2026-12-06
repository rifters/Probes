#ifndef PHASE_C_CLIENT_CHAIN_H
#define PHASE_C_CLIENT_CHAIN_H

#include <stddef.h>
#include <stdint.h>

typedef int (*ClientChainRead)(uintptr_t address, void* output, size_t length);

const char* ResolveClientFromApp(ClientChainRead read, uintptr_t app,
                                 uintptr_t* ui, uintptr_t* client);

#endif
