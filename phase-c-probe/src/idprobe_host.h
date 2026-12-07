#ifndef PHASE_D_IDPROBE_HOST_H
#define PHASE_D_IDPROBE_HOST_H

#include <stdint.h>

/* Where the probe finds the game's code. In the game these come from the build
   1317040 RVAs; the simulated test host passes its own through the
   PHASE_D_TEST_HOST environment variable. */
struct IdProbeAddresses {
    uintptr_t ui_loop;     /* UiCommandLoop(app) */
    uintptr_t item_lookup; /* ItemInfoLookup(itemId, itemDb) */
};

#endif
