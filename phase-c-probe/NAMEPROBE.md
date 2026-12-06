# Hookless Phase C name probe 0.1.1

This probe does **not** hook or patch game code and does not write to game
memory. It polls the build-1317040 G chain and custom string store using
`ReadProcessMemory`, logging new string entries after the initial baseline.
The G-chain and store offsets are not yet live-verified. Version 0.1.1 reports
the exact pointer-chain or store-read stage that fails.

## Test steps

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-c-nameprobe-0.1.1.dll` beside the controller's `dinput8.dll`.
3. Add this block to `controller.ini` without removing other entries:

   ```ini
   [mod]
   path = phase-c-nameprobe-0.1.1.dll
   id = phase-c-nameprobe-0.1.1
   ```

4. Launch once. The novelty gate should block the new DLL and print an approval
   block in `controller-report.txt`. Review and add that block to
   `controller-registry.ini`.
5. Relaunch and load the world. Wait for `[store] baseline established` in
   `phase-c-nameprobe.log`.
6. On a scratch chest, set or change the custom name to a unique test string
   such as `PC NAME PROBE 1`. Wait a few seconds, then exit the game.
7. Send `phase-c-nameprobe.log`. A successful result should include the
   unique test string with its string ID.

The probe only observes strings added or changed after its baseline. Renaming a
scratch chest is the in-game test action; do not use a chest containing anything
you care about. The DLL itself does not rename, empty, or otherwise alter the
chest.

If the log shows `[wait]`, send the full log; the message names the first
unreadable, null, or unexpected pointer in the chain. If the baseline succeeds
but the renamed chest name does not appear, that name may not be stored in this
client string store; the next investigation will use the known ECS registry
route. The probe starts a fresh log each time the game loads it.

To remove the probe, exit the game, remove its `[mod]` block from
`controller.ini`, and remove the DLL. Do not remove any other mod entries.
