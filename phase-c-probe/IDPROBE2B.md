# Phase D step 2B: diagnostic probe 0.2.0 (read only)

A single-player diagnostic for Enshrouded build 1317040, loaded through
RiftedShroudController. Step 2's probe called `ItemInfoLookup` live for the
four test items and got NULL for all four, even though the game itself calls
that function millions of times. This probe finds out why: it tracks every
distinct itemDb pointer the game itself passes (first-learned vs in-world),
captures one whole live game call and replays that exact (itemId, itemDb)
pair from the UI thread, samples the game's own lookups, and re-runs the four
test lookups with the fresh in-world db. It does not write inventory, chest,
or save data, and it sends nothing anywhere.

## What it changes in the running game

- It hooks the entry of `UiCommandLoop` (RVA `0x00856b60`), the same hook the
  name probe 0.3.0 and the inventory probe 0.1.0 ran with in the game. It only
  uses the hook for a once-per-frame callback on the UI thread.
- It hooks `ItemInfoLookup` (RVA `0x00eb4fc0`) to learn the game's item
  database pointers from the game's own calls, then calls the original for
  the captured pair and the four test ids. A function another mod already
  hooked keeps that mod in the chain: the probe never overwrites another
  mod's hook, and Kiln's `ItemRegistryFind` is the same function. It never
  redirects the UiCommandLoop callsite (RVA `0x008574b4`, Kiln's).
- On the game's UI thread it replays one captured live call and calls
  `ItemInfoLookup` four times, then copies the debug name and maxStack out
  of each ItemInfo record. A lookup that faults is reported as FAIL instead
  of crashing the game.

The hook and the lookups passed against a simulated game under Wine.
**The live run is still the check.** A crash or a wrong reading is possible.
Use a scratch world or a save you have backed up.

## Test steps

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-d-idprobe-0.2.0.dll` beside the controller's `dinput8.dll` and
   replace the id-probe entry with:

   ```ini
   [mod]
   path = phase-d-idprobe-0.2.0.dll
   id = phase-d-idprobe-0.2.0
   ```

3. Launch once. If the novelty gate blocks the DLL, add its approval block from
   `controller-report.txt` to `controller-registry.ini` and relaunch.
4. Load the world and play normally for about a minute, with the HUD up.
   The probe needs the game itself to call `ItemInfoLookup` while the world
   is loaded (in-world calls, not just menu calls) before it can run the
   replay and the four test lookups.
5. Exit the game and send `phase-d-idprobe-0.2.0.log` from beside the DLL.

The log lists the db set, the sampled game lookups, the replay, one line per
test item, and a summary. Review it before sharing. It is rewritten on each
launch.

## Reading the log

| Line | What it confirms |
|---|---|
| `[game] timestamp=1796228141 image_size=44544000` | the expected game build |
| `[fn] ItemInfoLookup RVA=0x00eb4fc0 starts with the expected bytes` | the lookup function is where expected |
| `[entry] state=original prologue` | the frame hook is in place |
| `[lookup] ItemInfoLookup entry: original prologue` | the lookup hook is on the unhooked function |
| `[lookup] ItemInfoLookup entry: existing hook (...) leads to 0x...; it stays in the chain` | another mod had already hooked it; that mod stays in the chain |
| `[db] first itemDb: 0x... (game call N, client null)` | the db the Step 2 probe used |
| `[dbset] distinct itemDb pointers seen: K` + the list with first-seen call numbers and client state | whether the game uses more than one db, and when each appears |
| `[db] in-world itemDb: 0x... (game call M, client ready)` | the db the game passes once the world is loaded |
| `[sample] id=0x... db=0x... game returned non-NULL` | the game gets results with that db in-world |
| `[replay] id=0x... db=0x... game returned 0x...; replay returned 0x... PASS/FAIL` | whether the UI-thread call reproduces the game's own call |
| `[thread] ui thread=... last game call thread=...` | whether the calls come from different threads |
| `[item] 0x2b0cf1d5 Material_T1_Wood_Logs: ... PASS` | Wood Logs' debug name and maxStack match the catalog |
| `[result] 4 of 4 PASS - the id bridge holds` | step 2's answer, redone with the right db |

How to read the outcome — only one branch applies:

- **Fresh-db lookups PASS (4 of 4).** The db was stale. The id bridge holds
  when called with the in-world db.
- **Fresh-db lookups still NULL, but the replay returns non-NULL.** The
  UI-thread call path works and the captured pair works — so the fault is
  the pair used for the test ids. Next step: log any game call whose id is
  one of the four test ids, with its db and return value.
- **Replay returns NULL while the game got non-NULL for the same pair.**
  Call context. The same (id, db) that works for the game fails from the UI
  thread. Next step is a design discussion, not a silent follow-on build.
- **No in-world game call ever arrives.** Missing precondition, not a
  failure of the bridge. Load the world and wait longer; the HUD calls
  ItemInfoLookup on its own.

If it stops earlier:

- `[error] probe not started: ...` means nothing, or only the frame hook,
  was installed. The lines above it say which part failed.
- `[wait] client ready but no in-world ItemInfoLookup call captured yet`
  means the world is loaded but no in-world call has been captured. Load
  the world and wait; the HUD calls it on its own.
- `[wait] in-world ItemInfoLookup calls seen but none returned non-NULL yet`
  means in-world calls arrive but the game itself gets NULL for them so far.
- `[item] ... FAIL` names the item and the reason (NULL return, unreadable
  name, or a mismatch against the catalog). Report the FAIL lines.
- `faults recovered=N` in the `[live]` lines counts lookups that would have
  crashed; anything above 0 is worth reporting.

A maxStack of 65535 with a matching debug name is likely RAL's 65k stack
change, not a broken id bridge; the debug-name match is the decisive check.
The log marks that case `(maxStack 65535, likely RAL; debug name matches)`.

Do not start step 3 on a mismatch. Report which branch the log lands in
and wait for the go-ahead.

## Remove

Exit the game, remove the probe's `[mod]` block from `controller.ini`, and
delete the DLL. The hooks exist only in the running process; nothing on disk is
patched.
