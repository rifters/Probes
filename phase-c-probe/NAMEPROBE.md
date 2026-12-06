# Phase C client-capture name probe 0.2.4

This probe targets Enshrouded build 1317040. It redirects one verified
`UiCommandLoop` callsite to a small forwarding function, captures the app
argument, then calls the original function unchanged. The worker follows the
Quick Deposit app → UI → client chain and reads the client string store with
`ReadProcessMemory`. It does not modify inventory or chest data.

Version 0.2.4 uses `app + 0x358e0` for the UI pointer, an offset supplied
from build-1317040 executable analysis. The UI-to-client offset remains
`+0x1b8`. The old `client + 0xf0` store offset and store layout are still
unverified on this build. A non-null pointer and sane capacity alone do not
prove that a known chest name resolves.

The callsite and target are checked against the expected bytes and RVAs before
the probe patches the call displacement. If another mod changed those bytes,
the probe stops without installing the redirect. This is native code patching:
test on a scratch-world setup, expect startup stability to need live
confirmation, and do not load it alongside mods that alter the same callsite.

## Test steps

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-c-nameprobe-0.2.4.dll` beside the controller's `dinput8.dll`.
   Remove the old name-probe DLL and replace its existing mod
   entry with this one:

   ```ini
   [mod]
   path = phase-c-nameprobe-0.2.4.dll
   id = phase-c-nameprobe-0.2.4
   ```

3. Launch once. The caller argument-setup bytes are checked against
   the UiCommandLoop row of the 0.1.7 diagnostic (`48 8B CE` immediately
   before `E8 A7 F6 FF FF`). The `[callsite]` line logs the observed bytes.
   If the novelty gate blocks the DLL, review its approval block
   in `controller-report.txt`, add it to `controller-registry.ini`, and relaunch.
4. Load the world and check `phase-c-nameprobe.log` beside the DLL. The expected
   sequence is `[hook] ... forwarding enabled`, `[client] ready`, and
   `[store] baseline established`.
5. Only after the baseline appears, rename a scratch chest to a unique label
   such as `PC NAME PROBE 2`. Wait a few seconds, exit the game, and send the
   log. Seeing the label and an ID would support the store layout; it does not
   prove the chest's ECS component references that ID. That requires a separate
   entity/component lookup, which this probe does not yet implement.

If the log contains `[error]`, send the full log and do not retry the chest
rename. If it stays at `[wait] waiting for UiCommandLoop app argument`, the
redirect was installed but its caller has not run. If it reports a client-chain
or store error, send that message; it identifies the first pointer that failed.
For this diagnostic run, remain in a fully loaded world for at least 30 seconds
and send the full log, including `[chain]` lines. No chest rename is needed if
the baseline never appears. New or changed strings may include other player
text; review the log before sharing it.
The probe starts a fresh log each time it is loaded.

To remove the probe, exit the game, remove its `[mod]` block from
`controller.ini`, and remove the DLL. Restart the game after removal so the
patched callsite and pinned process state are no longer active.
