#ifndef PHASE_D_INVPROBE_HOST_H
#define PHASE_D_INVPROBE_HOST_H

#include <stdint.h>

#define INVPROBE_VIEW_SITES 6u

/* Where the probe finds the game's code. In the game these come from the build
   1317040 RVAs; the simulated test host passes its own through the
   PHASE_D_TEST_HOST environment variable. */
struct InvProbeAddresses {
    uintptr_t ui_loop;        /* UiCommandLoop(app) */
    uintptr_t view_init;      /* ViewInit(iter, view, size) */
    uintptr_t get_component;  /* GetEntityComponent(out16, registry, &type, entity) */
    uintptr_t get_entity;     /* GetEntity(iter, entity) */
    uintptr_t view_sites[INVPROBE_VIEW_SITES]; /* `call ViewInit` instructions */
};

#endif
