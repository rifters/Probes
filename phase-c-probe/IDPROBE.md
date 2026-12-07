# Phase D step 2: id probe 0.1.0 (read only)

A single-player diagnostic for Enshrouded build 1317040, loaded through
RiftedShroudController. It calls the game's `ItemInfoLookup` live for the four
test items (Wood Logs, Stone, Bronze Sword, Rough Stone Block) and logs each
debug name and maxStack against the Kiln catalog. It does not write inventory,
chest, or save data, and it sends nothing anywhere.

## What it changes in the running game

- It hooks the entry of `UiCommandLoop` (RVA `0x00856b60`), the same hook the
  name probe 0.3.0 and the inventory probe 0.1.0 ran with in the game. It only
  uses the hook for a once-per-frame callback on the UI thread.
- **New in this probe:** it hooks `ItemInfoLookup` (RVA `0x00eb4fc0`) to learn
  the game's item database pointer from the game's own calls — the HUD looks
  items up constantly — then calls the original for the four test ids. A
  function another mod already hooked keeps that mod in the chain: the probe
  never overwrites another mod's hook, and Kiln's `ItemRegistryFind` is the
  same function. It never redirects the UiCommandLoop callsite (RVA
  `0x008574b4`, Kiln's).
- On the game's UI thread it calls `ItemInfoLookup` four times and copies the
  debug name and maxStack out of each ItemInfo record. A lookup that faults
  is reported as FAIL instead of crashing the game.

The hook and the four lookups passed against a simulated game under Wine.
**The live run is still the check.** A crash or a wrong reading is possible.
Use a scratch world or a save you have backed up.

## Test steps

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-d-idprobe-0.1.0.dll` beside the controller's `dinput8.dll` and
   replace the inventory-probe entry with:

   ```ini
   [mod]
   path = phase-d-idprobe-0.1.0.dll
   id = phase-d-idprobe-0.1.0
   ```

3. Launch once. If the novelty gate blocks the DLL, add its approval block from
   `controller-report.txt` to `controller-registry.ini` and relaunch.
4. Load the world and play normally for about a minute. The probe needs the
   game itself to call `ItemInfoLookup` once (the HUD does this on its own)
   before it can run the four test lookups.
5. Exit the game and send `phase-d-idprobe.log` from beside the DLL.

The log lists one line per test item and a summary. Review it before sharing.
It is rewritten on each launch.

## Reading the log

| Line | What it confirms |
|---|---|
| `[game] timestamp=1796228141 image_size=44544000` | the expected game build |
| `[fn] ItemInfoLookup RVA=0x00eb4fc0 starts with the expected bytes` | the lookup function is where expected |
| `[entry] state=original prologue` | the frame hook is in place |
| `[lookup] ItemInfoLookup entry: original prologue` | the lookup hook is on the unhooked function |
| `[lookup] ItemInfoLookup entry: existing hook (...) leads to 0x...; it stays in the chain` | another mod had already hooked it; that mod stays in the chain |
| `[db] itemDb learned: 0x...` | the game called `ItemInfoLookup` and the database pointer was learned |
| `[item] 0x2b0cf1d5 Material_T1_Wood_Logs: ... PASS` | Wood Logs' debug name and maxStack match the catalog |
| `[result] 4 of 4 PASS - the id bridge holds` | step 2's answer |

Success is `[result] 4 of 4 PASS`.

If it stops earlier:

- `[error] probe not started: ...` means nothing, or only the frame hook,
  was installed. The lines above it say which part failed.
- `[wait] itemDb not learned yet: ...` means the game has not called
  `ItemInfoLookup` since the probe loaded. Load the world and wait; the HUD
  calls it on its own.
- `[item] ... FAIL` names the item and the reason (NULL return, unreadable
  name, or a mismatch against the catalog). Report the FAIL lines.
- `faults recovered=N` in the `[live]` lines counts lookups that would have
  crashed; anything above 0 is worth reporting.

## Remove

Exit the game, remove the probe's `[mod]` block from `controller.ini`, and
delete the DLL. The hooks exist only in the running process; nothing on disk is
patched.
