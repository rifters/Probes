# Phase C controller diagnostic 0.1.6

This diagnostic checks that RiftedShroudController can load the DLL and that
three signatures can be found in the loaded game. It also groups candidate
`ViewInit` call bytes by the six client ECS systems Quick Deposit uses for
registry capture, following chained unwind entries in the same way its source
does. It logs candidate RVAs and surrounding bytes to check their instruction
boundaries. These remain byte-level candidates, not disassembled calls. It does
not read chest names, install hooks, write game memory, or change inventory.

## Install and test

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-c-diagnostic-0.1.6.dll` alongside the controller's `dinput8.dll`.
3. Add this block to `controller.ini`, without removing existing entries:

   ```ini
   [mod]
   path = phase-c-diagnostic-0.1.6.dll
   id = phase-c-diagnostic
   ```

4. Launch the game and exit. The controller initially blocks the unapproved
   DLL and puts an approval block in `controller-report.txt`. Review the
   block and paste it into `controller-registry.ini`.
5. Launch again and open your solo world. After the game has loaded, check
   `controller-report.txt` and `phase-c-diagnostic.log` beside the DLL. Share
   the diagnostic log; the controller report may contain local paths, so
   remove any information you do not wish to share.

The diagnostic reads the game's loaded executable, not the on-disk executable.
A missing signature can also mean another mod patched it. It is not proof of
an incompatible game by itself. A system listed as missing may mean the current
game build changed the catalog layout. A zero `ViewInit` call count means this
diagnostic did not verify a usable registry-capture call site; no hook should be
installed based on that log.

The `E8` counts are candidate bytes only. Do not treat them as verified direct
calls without instruction decoding. Nonzero counts help identify which ECS
systems contain likely call sites for follow-up disassembly.

To remove the diagnostic, exit the game, remove its `[mod]` block from
`controller.ini`, and remove the DLL. Do not remove other mod entries.
