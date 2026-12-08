# Step 2B diagnostic plan — why did ItemInfoLookup return NULL? (phase-d-idprobe-0.2.0)

Pre-planned process for the Phase D Step 2B diagnostic probe build. Send to
Eric for approval BEFORE any build is attempted. If the build gets flagged or
pulled, this plan is the record of what was intended.

## What the Step 2 live log showed

`phase-d-idprobe-live-2026-12-08.log`, read in full. The Step 2 probe
(`phase-d-idprobe-0.1.0.dll`) ran clean and still returned 0 of 4 PASS.

| Log fact | What it proves |
|---|---|
| `[game] timestamp=1796228141 image_size=44544000` | Right build, 1317040 |
| `[fn] ItemInfoLookup RVA=0x00eb4fc0 starts with the expected bytes`, `[entry] state=original prologue`, both hooks installed | Hooks are on the right functions, nothing else had hooked them |
| `[db] itemDb learned: 0x3004ec5fbb8 (from game call 496)` at callbacks=33 | itemDb was learned from the game's own call — very early, while the client pointer was still null |
| `[wait] UI+0x1b8 client pointer is null` from callbacks=33 to callbacks=5899 | The world/client was not ready for most of the run |
| `[client] ready ... client(ui+0x1b8)=0x3002f80ffa0` | Client became ready late; the four test lookups ran once, right after |
| All four `[item] ... ItemInfoLookup returned NULL FAIL` | Wood Logs, Stone, Bronze Sword, Rough Stone Block all NULL |
| `[live] ... lookups done=1 faults recovered=0`, lookup calls reaching 18,613,771 | No crash, no fault; the game itself calls ItemInfoLookup millions of times |
| Client pointer null again at the end (logout) | Normal session end |

The ids are not the problem: Step 1 proved Wood Logs `0x2b0cf1d5` and Stone
`0x25a43c2f` live in inventories with those exact ids. The function is not
the problem: the game calls it constantly and gets results. The gap is in
what the probe called it *with* and *from where* — and the 0.1.0 log cannot
answer that, because of one design detail in `src/idprobe.c`:

- `item_lookup_detour` records itemDb with
  `InterlockedCompareExchangePointer(&learned_item_db, itemDb, NULL)` — it
  keeps the **first** non-null pointer it ever sees and never updates it.
- The probe thread logs `[db] itemDb learned` only when the learned value
  changes, so it can never show whether the game passes a **different**
  database pointer later (in-world) than the one it passed at game call 496
  (menu/loading).

That blind spot is exactly what this diagnostic closes.

## Goal

Settle which of the two live hypotheses explains the four NULLs:

1. **Stale database.** The itemDb learned at game call 496 (before the
   world/client was ready) is a different or empty database from the one the
   game uses in-world. The probe called the lookup against the wrong db.
2. **Call context.** The probe calls ItemInfoLookup from the UI thread via
   the UiCommandLoop callback, while the game's own calls may come from a
   different thread or need state the UI thread lacks — so the same call
   that works for the game returns NULL from the probe.

The probe must produce log lines that separate these two, not just repeat
the 0 of 4 result.

## Design — diagnostic probe, builds on the proven 0.1.0

New DLL `phase-d-idprobe-0.2.0.dll`, source `src/idprobe2b.c` in the Probes
repo (`phase-c-probe/`), created by copying `src/idprobe.c` 0.1.0 and making
only the changes below. The 0.1.0 source and DLL stay untouched, so the Step 2
run remains reproducible. It reuses the 0.1.0 modules unchanged:
`direct_hook.c`, `callsite_redirect.c`, `fault_guard.c`, `code_memory.c`,
`client_chain.c`, `entry_guard.c`, `inventory_layout.c`.

Same safety rules as 0.1.0:

- Hooks **UiCommandLoop entry** (RVA `0x00856b60`) for a UI-thread callback.
- Hooks **ItemInfoLookup** (RVA `0x00eb4fc0`) and **chains onto any existing
  hook** — never overwrites another mod's hook. Kiln's `ItemRegistryFind`
  is the same function; the chain handles it.
- **Never redirects the UiCommandLoop callsite** (RVA `0x008574b4`, Kiln's).
- Byte-verifies ItemInfoLookup at startup; if the bytes do not match, logs
  that and does nothing.
- All test calls go through the fault guard (`FaultGuardCall4`): a fault is
  reported as FAIL, never a crash.
- **Read-only.** No inventory, chest, or save writes. Sends nothing anywhere.
- Log is written beside the DLL, rewritten on each launch.

What changes from 0.1.0:

1. **Track every distinct itemDb pointer, not just the first.** The detour
   keeps a small bounded set (cap 8 distinct pointers; extras counted, not
   stored) of the itemDb values the game itself passes, each with the game
   call number it was first seen at and whether the client pointer was null
   or ready at that moment. The probe thread logs the set as `[dbset]` lines.
   This answers directly whether the db pointer changes between menu and
   in-world.
2. **Keep the latest in-world itemDb.** Alongside the first-learned db, keep
   the most recent non-null db from a game call that arrived while the
   client pointer was ready. Log both as `[db] first itemDb: 0x... (game
   call N, client null)` and `[db] in-world itemDb: 0x... (game call M,
   client ready)`. The test lookups use the **in-world** db, not the first
   one.
3. **Capture one live game call, whole.** The detour records the most recent
   in-world game call as a single record: `(itemId, itemDb, returned
   ItemInfo pointer or NULL, thread id)`. Only calls where the client
   pointer is ready count. The record is kept in a few atomics — no logging,
   no allocation, no guarded calls inside the detour, same as 0.1.0.
4. **Sample the game's own lookups.** Record the first 8 distinct itemIds
   the game looks up while in-world, each with the db it passed and whether
   the game got a non-NULL result back. Logged as compact `[sample]` lines.
   This shows whether the game itself gets non-NULL results with the db the
   probe is using. Bounded so the log stays small despite millions of calls.
5. **Replay the captured pair exactly.** On the UI thread, after the client
   is ready and at least one in-world game call has been captured, call the
   original ItemInfoLookup with the **exact (itemId, itemDb) pair from the
   captured live call** — the same argument slots the game passed, whatever
   their roles — and log the returned pointer. Only replay a pair where the
   game itself got a non-NULL result; a pair the game also got NULL for
   proves nothing and is skipped in favour of the next captured one.
6. **Run the four test lookups with the fresh in-world db.** Same four ids,
   same reads, same catalog comparison as 0.1.0:
   debug name (BlobString at ItemInfo `+0x820`: int32 relative offset +
   uint32 length) and maxStack (u16 at `+0x14`).

   | Item | Live id | Catalog name | maxStack |
   |---|---|---|---|
   | Wood Logs | `0x2b0cf1d5` | `Material_T1_Wood_Logs` | 250 |
   | Stone | `0x25a43c2f` | `Build_TerrainMaterial_T1_Stone` | 1000 |
   | Bronze Sword | `0x43108313` | `Weapon_T1_1H_SwordEpic_01` | 1 |
   | Rough Stone Block | `0x81ae592d` | `Block_T1_Stone_Rough_CRAFTING` | 5000 |
7. **Log thread ids.** The UI-thread callback logs its thread id; the
   captured live-call record carries the game call's thread id. If they
   differ, that is direct evidence for the call-context hypothesis.
8. **Gate the test run on in-world evidence.** The replay and the four test
   lookups run once, only after the client pointer is ready AND at least one
   in-world game call has been captured. If the world never loads or no
   in-world call arrives, the probe waits and logs that — it does not fall
   back to the first-learned db.

Stop conditions (the probe stops and reports instead of guessing):

- No in-world game call arrives (no in-world itemDb) — it logs that and
  waits; it does not call the function with the stale first-learned db.
- The replay or a test lookup faults — logged as FAIL for that call, never
  a crash.
- The result is a mismatch — logged, and the run stops for the go-ahead.
  No Step 3 work starts on a mismatch.

## Reading the log — the decision matrix

Expected new lines (in addition to the 0.1.0 lines, which still appear):

| Line | What it confirms |
|---|---|
| `[db] first itemDb: 0x... (game call 496, client null)` | The db the Step 2 probe used |
| `[dbset] distinct itemDb pointers seen: K` + the list with first-seen call numbers and client state | Whether the game uses more than one db, and when each appears |
| `[db] in-world itemDb: 0x... (game call M, client ready)` | The db the game passes once the world is loaded |
| `[sample] id=0x... db=0x... game returned non-NULL` | The game gets results with that db in-world |
| `[replay] id=0x... db=0x... game returned 0x...; replay returned 0x... PASS/FAIL` | Whether the UI-thread call reproduces the game's own call |
| `[thread] ui thread=... last game call thread=...` | Whether the calls come from different threads |
| `[item] 0x... ... PASS/FAIL` (four lines, fresh in-world db) | The Step 2 check, redone with the right db |
| `[result] N of 4 PASS ...` | The verdict for this run |

How to read the outcome — only one branch applies:

- **Fresh-db lookups PASS (4 of 4).** Hypothesis 1 confirmed: the db was
  stale. The id bridge holds when called with the in-world db. These four
  PASS lines are the Step 2 answer; the fix for any successor code is to
  always use the latest in-world db, never the first observed one.
- **Fresh-db lookups still NULL, but the replay returns non-NULL.** The
  UI-thread call path works and the captured pair works — so the fault is
  the pair used for the test ids: either the test ids live in a different
  db than the in-world one sampled, or the four test ids are not found
  through this function with this db. Next step: log any game call whose id
  is one of the four test ids, with its db and return value, to find which
  db the game uses for those exact ids.
- **Replay returns NULL while the game got non-NULL for the same pair.**
  Hypothesis 2 confirmed: call context. The same (id, db) that works for
  the game fails from the UI thread. Next step is a design discussion, not
  a silent follow-on build: the test lookups would have to run from inside
  the detour on the game's own thread, right after the game's own call
  returns — or the thread/state difference has to be identified first.
- **Replay NULL and the game also got NULL for that pair.** The pair itself
  returns NULL even for the game; the probe skips it and replays the next
  captured pair where the game got non-NULL. If no captured pair ever
  returns non-NULL for the game, the sampled db is not the lookup db at
  all, and the `[dbset]` list is the evidence for what to try next.
- **No in-world game call ever arrives.** Missing precondition, not a
  failure of the bridge. Load the world and wait longer; the HUD calls
  ItemInfoLookup on its own (Step 2 saw millions of calls).

RAL caveat (carried from Step 2): Eric's max stacks are 65k through RAL.
If a maxStack reads 65535 instead of the catalog value, treat that as
likely RAL's stack change, not by itself as a broken id bridge. The debug
name match is the decisive check.

## Build

- Toolchain: MinGW-w64 GCC 13 (`x86_64-w64-mingw32-gcc`), MinHook at the
  commit in `dependencies.lock` (v1.3.4, `c3fcafdc10146beb5919319d0683e44e3c30d537`).
  Same build-script pattern as `build-idprobe.cmd`; new script
  `build-idprobe2b.cmd` compiling `src/idprobe2b.c` with the same unchanged
  modules.
- Wine tests first, extending `tests/idprobe_host_windows_test.c` (same
  harness shape as the 0.1.0 test): a simulated game that calls
  ItemInfoLookup with a first db, then switches to a second db after
  "client ready"; a captured pair the simulated game returns non-NULL for,
  replayed from the UI thread; a chained ItemInfoLookup redirect; a lookup
  that returns NULL; a BlobString debug name; a maxStack read. The DLL is
  only built after the Wine tests pass.
- Versioned filename: `phase-d-idprobe-0.2.0.dll`, log file
  `phase-d-idprobe-0.2.0.log` beside the DLL (a new log name, so the Step 2
  evidence is not overwritten). SHA-256 recorded on delivery. Zip name
  carries the version.

## Staging (before the build runs)

1. This plan is committed to `phase-d-wip` first.
2. The probe source (`src/idprobe2b.c` + build script + Wine test) is
   committed to `phase-d-wip` BEFORE the DLL is built, so the build is
   reproducible and nothing is lost if it gets flagged or pulled.
3. Only then is the DLL built and delivered to the PC Downloads share,
   size-verified, with its SHA-256.
4. The 0.1.0 source, DLL, and live log stay untouched.

## Live test

Eric runs `phase-d-idprobe-0.2.0.dll` in the game (same install pattern as
IDPROBE.md, new names) and sends the log. Report after the run and wait for
the go-ahead before Step 3 or any follow-on probe.

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-d-idprobe-0.2.0.dll` beside the controller's `dinput8.dll`
   and replace the id-probe entry with:

   ```ini
   [mod]
   path = phase-d-idprobe-0.2.0.dll
   id = phase-d-idprobe-0.2.0
   ```

3. Launch once. If the novelty gate blocks the DLL, add its approval block
   from `controller-report.txt` to `controller-registry.ini` and relaunch.
4. Load the world and play normally for about a minute, with the HUD up.
   The probe needs the game itself to call ItemInfoLookup while the world
   is loaded (in-world calls, not just menu calls) before it can run the
   replay and the four test lookups.
5. Exit the game and send `phase-d-idprobe-0.2.0.log` from beside the DLL.

The log lists one line per test item plus the `[dbset]`, `[sample]`,
`[replay]`, and `[thread]` lines, and a summary. Review it before sharing.
It is rewritten on each launch.

Remove after the run: exit the game, remove the probe's `[mod]` block from
`controller.ini`, and delete the DLL. The hooks exist only in the running
process; nothing on disk is patched.

## If it still returns NULL

Do not start Step 3. The decision matrix above names the next step for the
branch the log lands in — report which branch it is and wait for the
go-ahead. In particular, a "call context" outcome (replay NULL) means the
next probe would have to call from inside the detour on the game's own
thread; that is a design change to discuss first, not a build to start
silently.

## Risks

- The itemDb pointers are heap addresses and change every run — compare
  first vs in-world only within one run, never against the Step 2 value
  `0x3004ec5fbb8`.
- The replay calls the original from the UI thread, exactly as 0.1.0's test
  lookups did — fault-guarded the same way, so a fault is a FAIL line, not
  a crash.
- The detour stays minimal (a few atomic stores, no logging, no allocation);
  the bounded db set and 8-entry id sample keep the log small despite the
  millions of game calls.
- If the game passes more than 8 distinct db pointers, the set counts the
  extras instead of storing them; the count is logged.
- Same flagging risk as the earlier probes (the provider flags hook + read
  techniques). The plan and the source are on the branch first, so a flagged
  build loses nothing.
- The debug-name BlobString layout (`+0x820`, relative offset + length) and
  maxStack (`+0x14`) come from QD's source on older builds. The live run is
  the check: a mismatch is reported as FAIL, not papered over.
