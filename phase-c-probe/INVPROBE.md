# Phase D step 1: inventory probe 0.1.0 (read only)

A single-player diagnostic for Enshrouded build 1317040, loaded through
RiftedShroudController. It finds every inventory that holds Wood Logs, logs the
raw bytes of its slots, and reports which slot offset holds the stack count.
It does not write inventory, chest, or save data, and it sends nothing anywhere.

## What it changes in the running game

- It hooks the entry of `UiCommandLoop` (RVA `0x00856b60`), the same hook the
  name probe 0.3.0 ran with in the game.
- **New in this probe:** it redirects six `call ViewInit` instructions (the
  client systems `client_cursor`, `render_collection_models`,
  `local_player_ui_render_setup`, `setup_actionbar`, `inventory_setup`,
  `inventory_setup_init`) to learn the game's ECS registry, then passes each
  call on unchanged. A call another mod already redirected keeps that mod in
  the chain.
- On the game's UI thread it calls two game lookup functions, `GetEntity` and
  `GetEntityComponent`, and copies bytes. A lookup that faults is skipped and
  counted instead of crashing the game.

The hook, the redirects and the whole scan passed against a simulated game
under Wine. **None of the new parts has run in the real game.** A crash or a
wrong reading is possible. Use a scratch world or a save you have backed up.

While it searches for the inventory component, the game may stutter slightly
for a few seconds (up to 25 ms of work per quarter second). After that it
re-reads the inventories every 5 seconds.

## Test steps

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-d-invprobe-0.1.0.dll` beside the controller's `dinput8.dll` and
   replace the name-probe entry with:

   ```ini
   [mod]
   path = phase-d-invprobe-0.1.0.dll
   id = phase-d-invprobe-0.1.0
   ```

3. Launch once. If the novelty gate blocks the DLL, add its approval block from
   `controller-report.txt` to `controller-registry.ini` and relaunch.
4. Load the world. In the scratch chest ("PC NAME PROBE 2") put **exactly 7
   Wood Logs in one slot and 3 Stone in another, nothing else**.
5. Stand next to that chest for about a minute. The chest only exists for the
   game client while you are near it.
6. Exit the game and send `phase-d-invprobe.log` from beside the DLL.

The log lists the contents of every inventory near you that holds Wood Logs,
including your own backpack if you carry any, and those chests' custom names.
Review it before sharing. It is rewritten on each launch.

## Reading the log

| Line | What it confirms |
|---|---|
| `[game] timestamp=1796228141 image_size=44544000` | the expected game build |
| `[fn] ... starts with the expected bytes` | the two lookup functions are where expected |
| `[viewinit] N of 6 calls redirected` | the registry can be learned |
| `[hook] installed at UiCommandLoop entry` | the frame hook is in place |
| `[registry] N seen through ViewInit` | the game called the redirected sites |
| `[scan] searched registry=... GetEntity check=8/8` | the entity table layout matches this build |
| `[inventory] component type A is the Inventory and type B the InventorySetup` | the chain chest -> setup -> pages was found |
| `[owner] entity=... links (entity:category): ...` | one inventory owner and its pages |
| `[slot] ...` | the raw 12 bytes of each used slot, and the same bytes as three u32 |
| `[name] owner=... text=PC NAME PROBE 2` | which owner is the scratch chest |
| `[count] RESULT owner=...: the count is the u32 at slot offset +4 ...` | step 1's answer, with the pide values |

Success is a `[count] RESULT` line for the owner whose `[name]` is the scratch
chest.

If it stops earlier:

- `[error] probe not started: ...` means nothing, or only pass-through
  redirects, were installed. The lines above it say which part failed.
- `[scan] registry=... skipped: ...` names the registry field or check that
  did not fit this build.
- `[scan] search pass N done: no inventory ... holds the Wood Logs id` means
  the chest was not loaded: stand closer, or the item id differs from the
  catalog id `0x2b0cf1d5`.
- `[count] owner=...: ... no slot offset holds 7 there and 3 in another` means
  the counts in that inventory are not 7 and 3; the `[slot]` lines still show
  the raw bytes.
- `faults recovered=N` in the `[live]` lines counts lookups that would have
  crashed; anything above 0 is worth reporting.

## Remove

Exit the game, remove the probe's `[mod]` block from `controller.ini`, and
delete the DLL. The hooks exist only in the running process; nothing on disk is
patched.
