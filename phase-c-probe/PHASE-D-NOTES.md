# Phase D handoff notes (updated 2026-12-07)

Where the Endless Chests successor work stands, so it can be picked up later.

**Read `PHASE-D-HANDOFF.md` first.** It is the user's current Phase D
specification (v3) and overrides anything here that disagrees with it: the write
goes through the game's InventoryTx transaction, not a raw component write, and
it lists the function addresses for build 1317040. It is stored as supplied.
v3 pins InventoryTx_ctor at `0x140223f90` and inventory_actions at `0x140409b10`
by disassembly (Dec 7, 2026); the old ctor candidate `0x1412c4550` is disproven.
Both still need a live test.

**Addresses: use the handoff's, and only those.** The user has already verified
them on build 1317040, so they do not need re-checking. The EMF docs list
addresses and RVAs for the OLD build 1269579. Never take an address from the
docs; calling one would hit the wrong code on this build.

## Status in one glance

| Phase | State |
|---|---|
| A anchors | done (`phase-a-anchor-verdict.md`) |
| B catalog | route chosen: Kiln `client.json`, 4,386 items |
| C name reading | **done, confirmed in the game** with probe 0.3.0 |
| D step 1, pin the count field (read only) | **done, confirmed live Dec 7 2026** — count is the u32 at slot offset +4 (see below) |
| D step 2, id bridge | catalog half done (live ids match `client.json` for all four test items); ItemInfoLookup cross-check not started |
| D step 3, write and confirm | not started; method specified in `PHASE-D-HANDOFF.md` (v3); must wait for step 2 |

Nothing has ever been written to game data. Every DLL so far only reads.

## Phase C result (live)

`phase-c-nameprobe-0.3.0.dll`, SHA-256
`7d9d25ef282dbba53396b02cf08f8bb2ca71fbea6e21a0f1e9d50fcbe3bacc62`, built from
commit `a518c67`. `src/direct_hook.c` was refactored afterwards (helpers moved
to `code_memory.c`, same behaviour, Wine tests pass), so a rebuild will not
reproduce that hash.

Log from the user's game, shortened:

```
[game] timestamp=1796228141 image_size=44544000
[target] UiCommandLoop RVA=0x00856b60 address=0x7ff6b77a6b60
[entry] state=original prologue; bytes=40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C
[hook] installed at UiCommandLoop entry; ...
[callback] first UiCommandLoop call seen; thread=43152 app=0x10029e04730
[wait] UI+0x1b8 client pointer is null                      (menus, before the world loads)
[client] ready app=0x10029e04730 ui(app+0x358e0)=0x1002305d9c0 client(ui+0x1b8)=0x3002f80ffa0
[store] ready store(client+0xf0)=0x3002c2091c8 capacity=2048; reading baseline
[store] baseline done; occupied=0 readable=0 listed=0
[new] id=4642519196441789534 length=12 text=metal scraps
[new] id=5769066155464590606 length=5 text=Empty
[new] id=12620298328747552424 length=14 text=Storage Chests
[new] id=7770092688642197248 length=10 text=ProbeMagic
[new] id=7477949588686296860 length=15 text=moonstone arrow
[new] id=11707195026197067683 length=15 text=PC NAME PROBE 2
[new] id=9828245967645426371 length=8 text=Philotes
[live] callbacks=2835 (+599) ... capacity=2048 occupied=7 readable=7 new_or_changed=7
```

What this establishes:

- The entry hook receives frames, about 60 a second. The other mod's redirect
  of the callsite at RVA `0x008574b4` does not bypass the function entry.
- `ui = *(app + 0x358e0)`, `client = *(ui + 0x1b8)`, store at `client + 0xf0`,
  and the store layout (`+0x198`, `+0x1a0`, `+0x1b8`, `+0x1d0`; entry `+0x18`,
  `+0x20`) all hold on this build.
- Two ids match the November Lua chestprobe watch ids in the successor plan:
  `7770092688642197248` is \"ProbeMagic\", and `-8618498106064125245` read as
  unsigned is `9828245967645426371`, \"Philotes\". The third watch id,
  `771603957609693226`, was not in the store in this session.
- The store is empty when the client first appears and fills a few seconds
  later, so names arrive as `[new]`, not `[baseline]`. A reader must not treat
  an empty store as \"no named chests\".

Not established: which chest carries which name. The ECS link (chest entity to
its CustomPlayerString id) is still unbuilt. The entry was unhooked in that
session, so chaining onto another mod's entry hook is only Wine-tested.

## Phase D specification

The full text is in `PHASE-D-HANDOFF.md`. In short: three steps, one at a time,
stop and report after each, no fill logic yet.

1. **Pin the count field, read only.** Scratch chest with exactly 7 Wood Logs
   and 3 Stone. The EMF layout says a slot is `{u32 itemId, u32 count, u32 pide}`
   with the count at `+4`; confirm it live and record the `pide` values.
2. **Verify the id bridge.** Live item id equals catalog id; cross-check with
   ItemInfoLookup (debug name `+0x820`, max stack `+0x14`).
3. **Write and confirm** on an unnamed scratch chest, through
   `InventoryTx_init` -> `addItems` -> `InventoryTx_commit`. 7 Wood Logs, then
   1 Bronze Sword, then 500 Rough Stone Block, each checked in game and across a
   save and reload.

Rules from the handoff that change earlier assumptions in this repo:

- The UiCommandLoop callsite at RVA `0x008574b4` belongs to Kiln. Keep using the
  entry hook at RVA `0x00856b60`, which chains onto an existing entry hook.
- For the read-only steps, null and capacity guarded reads are enough. Do not
  build heavier fault guards for them.
- The \"PC NAME PROBE 2\" chest can be used to identify the scratch chest by name.

Stone's catalog id is confirmed: `0x25a43c2f` = `Build_TerrainMaterial_T1_Stone`
(display \"Stone\", maxStack 1000), from `client.json` and live (see Step 1 result).

## Step 1 result (live, Dec 7 2026) — DONE

`phase-d-invprobe-0.1.0.dll`, SHA-256
`061f0a3bc2e06a9e8b5150fd1010662b17ab41e04093e4079009f5be432c40fa2`.
Full log: `phase-d-invprobe-live-2026-12-07.log` (48 scans, 22,758 callbacks).

The probe worked live, end to end: UiCommandLoop entry hook ran, all six
ViewInit redirects installed and held, 2 registries seen, **faulted=0, no crash**.
Component types identified live: Inventory = **276**, InventorySetup = **279**
(registry `0x3006c095ec0`).

**The count field is pinned: the count is the u32 at slot offset +4**, matching
`{u32 itemId, u32 count, u32 pide}` (12-byte slots, 8 slots per page). The u32
at +8 (pide) is 0 for the stackable test items. The probe's `[count] RESULT`
lines confirm this on THREE separate owners:

- owner 1036, the \"PC NAME PROBE 2\" chest (string id
  `11707195026197067683`): page 1036 slot 0 holds Wood Logs `0x2b0cf1d5` count
  **7**, slot 1 holds Stone `0x25a43c2f` count **3** — a clean chest with only
  those two stacks.
- owner 1 (the player, \"Philotes\"): the scan of the player's inventory found
  the Wood Logs slot holding 7 and the Stone slot holding 3 at +4.
- owner 6649 (another chest, no custom name): after the user moved items, its
  page 6649 slot 5 holds Wood Logs count 7 and slot 6 holds Stone count 3 at +4.

How the test ran (the user's account, which the log corroborates): he split
7 Wood Logs and 3 Stone in his inventory, the probe's scan saw them there, and
then he put them into the \"PC NAME PROBE 2\" chest. The probe searches **all**
inventories it can reach through the registries — there is no target limit or
direction to one chest — which is why the log reports results for the player,
chest 6649, and chest 1036. The big Wood Logs stack in chest 6649 read 12,753,
then 12,746 after he took 7 out.

Pide baseline: 0 for the stackable test items (Wood Logs, Stone). Equipment /
action-bar slots show count 1 with a real pide entity id (e.g. 6637–6656).

## Step 1 probe (built 2026-12-07, run live Dec 7 — PASSED)

`phase-d-invprobe-0.1.0.dll`, source `src/invprobe.c`, install steps and log
guide in `INVPROBE.md`. It writes nothing to game data.

How it works:

1. Hooks the `UiCommandLoop` entry (as name probe 0.3.0 does) for the client.
2. Redirects the six `call ViewInit` sites and records `*(*iter + 0x30)` as an
   ECS registry. An already redirected call is chained, not replaced. Site RVAs
   (diagnostic 0.1.6): `client_cursor` `0x00296e2d`, `render_collection_models`
   `0x00317af4`, `local_player_ui_render_setup` `0x0038d800`, `setup_actionbar`
   `0x0038dda7`, `inventory_setup` `0x0040c22e`, `inventory_setup_init`
   `0x0040c83a`.
3. On the UI thread, reads the registry's entity table and searches every
   component of every entity for the Wood Logs id `0x2b0cf1d5`, in slices of at
   most 25 ms per quarter second.
4. A hit on a 12-byte slot boundary is taken as the Inventory component only
   when another component of some entity parses as an InventorySetup whose
   links lead to it. That also gives the InventorySetup type. No component
   type number is hard-coded.
5. From then on, every 5 seconds: each inventory owner that holds Wood Logs is
   dumped (setup bytes, every page's used slots as raw bytes and as three u32),
   with the owner's custom name from the string store, and a `[count] RESULT`
   line when one slot offset holds 7 for Wood Logs and 3 for another stack.
   An owner is logged again only when its bytes change.

Parts of it:

- `src/callsite_redirect.c`: the `call rel32` redirect through a nearby relay.
- `src/fault_guard.c`: wraps the calls to GetEntity and GetEntityComponent and
  the table reads, so a bad pointer fails the lookup instead of crashing. The
  handoff said guarded reads would do for the read-only steps; the guard was
  already written and is kept only around these calls.
- `src/ecs_snapshot.c`: the entity table reader.
- `src/inventory_layout.c`: link parsing and the 7-and-3 offset search.
- `src/code_memory.c`: non-faulting copy and executable-address check.

Assumptions it tests live and reports on, all from Quick Deposit's source for
older builds:

- Entity table at `registry + 0x150` (occupancy bits), `+0x158` (capacity),
  `+0x170` (entity ids), `+0x188` (records); archetype at `record + 0x18`, its
  first 640 bits the component types. The probe compares eight records with
  what GetEntity returns and skips the registry if none agree.
- `GetEntityComponent(out16, registry, &type, entity)` returns the component
  pointer in `*result`; `GetEntity(iter, id)` with `iter = {desc}` and
  `*(desc + 0x30) = registry`.
- InventorySetup: 16 `u32` links at `+0`, 16 category bytes at `+0x40`
  (1 Customization, 2 Equipment, 3 Currency, 4 Generic, 5 Virtual, per EMF).

Verified so far only under Wine, against `tests/invprobe_host_windows_test.c`:
a simulated registry with decoy components, a chained redirect, a lookup that
faults, a component at the end of a page, the chest, a player carrying Wood
Logs, and a change of the chest's contents. **Now also verified live in the
game (Dec 7 2026) — see Step 1 result above.**

## Step 2 status (Dec 7 2026) — catalog half done

Live ids from the Step 1 log match `client.json` (Kiln catalog, 4,386 items,
game svn 1317040) for all four test items:

| Item | Live id | Catalog name | maxStack |
|---|---|---|---|
| Wood Logs | `0x2b0cf1d5` | `Material_T1_Wood_Logs` | 250 |
| Stone | `0x25a43c2f` | `Build_TerrainMaterial_T1_Stone` | 1000 |
| Bronze Sword | `0x43108313` | `Weapon_T1_1H_SwordEpic_01` | 1 |
| Rough Stone Block | `0x81ae592d` | `Block_T1_Stone_Rough_CRAFTING` | 5000 |

Wood Logs and Stone were seen live in the test chest and the player's
inventory; Rough Stone Block was seen live in the player's backpack (page 6659
slot 2, count 8). Bronze Sword has not been seen live yet.

Still open for Step 2: the ItemInfoLookup cross-check — call ItemInfoLookup
(`0x140eb4fc0`) for the test ids live and confirm debug name `+0x820` and
maxStack `+0x14` match the catalog. That needs a small probe build (a live
function call, not a catalog lookup). STOP on any mismatch.

## Write method and what is still open for step 3

An earlier version of these notes drew the write risk from Quick Deposit alone.
That was too narrow. The handoff settles the method from the EMF inventory docs
(`matenm/emf-enshrouded`, `docs/engine_parts/re_inventory_api.md` and
`inventory_crafting.md`): do not write Inventory component memory, because that
skips the pide spawn, the InventoryEmptyState update and the knowledge triggers.
Use the transaction. Addresses, the `addItems` signature, the 0x71B0-byte tx and
the 0xF0-byte setup block are all in `PHASE-D-HANDOFF.md` (v3).

Resolved since v2 (disassembly, Dec 7 2026 — live test still needed for both):

- **Constructor pinned.** `InventoryTx_ctor` is `0x140223f90` (the EMF
  array-setup short form hits exactly once in .text, inside the function
  starting there; shift +0x26290 = exactly the freeArrays shift). The old
  candidate `0x1412c4550` is **disproven** — do not use it.
- **Hook point pinned.** `inventory_actions` is `0x140409b10` (range
  `0x140409b10`–`0x14040c811`; shift +0xC600; ViewInit with the 0x1b8 iterator,
  server-world guard as first call, all eleven iterator offsets, full tx
  sequences). Details in the v3 handoff.

Remaining before step 3 can be built:

- **Thread and world.** The transaction runs inside a server-world program, not
  on the UI thread the name probe hooks. Single player hosts that world, but the
  write code has to run from the server program's hook. Live-test the
  `inventory_actions` hook before relying on it in a build.

How to use the EMF documents (not yet read from this workspace): read them for
method, not for addresses. What is needed from them is the detail for the two
open items above:

- for pinning `inventory_actions`: the hook approach, the 0x1B0-byte iterator
  layout and its accessors (`re_inventory_api.md` section 1), and how the 0xF0
  setup block is filled from that iterator;
- for the constructor: what the inline version does, meaning which arrays are
  set up after zeroing the tx, so the candidate can be confirmed or inlined.

Every address used in code comes from `PHASE-D-HANDOFF.md`. A function the
handoff does not list has to be found on build 1317040 before it is called.

Other public sources found by a GitHub search on 2026-12-06, file names only,
contents not read: ShroudForge (`bonsaibauer/shroudforge`, evidence docs on
native crafting transactions and an inventory-transaction inspector) and Kiln
(`frostdev-ops/kiln`, `native/services/items/`, including `pide.cpp`). All three
repositories are MIT licensed.

## Rebuilding the test setup

Toolchain: MinGW-w64 GCC 13 (`x86_64-w64-mingw32-gcc`), MinHook at the commit in
`dependencies.lock`. `build-nameprobe.cmd` shows the probe's source list.

The Windows tests ran under Wine 9.0 unpacked into a scratch directory, without
installing it:

```
apt-get download wine64 libwine libz-mingw-w64
for d in *.deb; do dpkg -x \"$d\" wine-root; done
cd wine-root/usr/lib/wine && rm wineserver && ln -s wineserver64 wineserver
cp wine-root/usr/x86_64-linux-gnu/wine/x86_64-windows/zlib1.dll \
   wine-root/usr/lib/x86_64-linux-gnu/wine/x86_64-windows/
export WINEPREFIX=$PWD/wine-prefix WINEDEBUG=-all \
       WINEDLLOVERRIDES=\"mscoree,mshtml=\" \
       WINEDLLPATH=$PWD/wine-root/usr/lib/x86_64-linux-gnu/wine
wine-root/usr/lib/wine/wine64 some-test.exe
```

Tests and what they need linked:

| Test | Sources besides the test file |
|---|---|
| `direct_hook_windows_test.c` | `direct_hook.c code_memory.c entry_guard.c` + MinHook |
| `callsite_redirect_windows_test.c` | `callsite_redirect.c code_memory.c` |
| `fault_guard_windows_test.c` | `fault_guard.c` |
| `invprobe_host_windows_test.c` | none; run with the inventory probe built `-DPHASE_D_TEST_HOST` (sources in `build-invprobe.cmd`) |
| `probe_host_windows_test.c` | none; run with a probe built `-DPHASE_C_TEST_HOST`, modes `clean`, `chained`, `unknown` |
| `entry_guard_test.c`, `client_chain_test.c`, `pattern_scan_test.c`, `ecs_snapshot_test.c`, `inventory_layout_test.c` | the matching `src/` file, any host compiler |

All of these passed on 2026-12-07 with the sources in this commit.

## Other files in this folder

- `src/string_store.*`, `chest_name.*`, `base_candidates.*`, `ecs_candidates.*`,
  `probe_snapshot.*` and their `tests/*.cpp`: early C++ readers with synthetic
  tests. They passed when written and were not rerun for this commit. Not used
  by any DLL. `chest_name` and `ecs_candidates` are close to what the
  name-to-chest link needs.
- `src/probe.cpp`, `build.cmd`, `exports.def`: the first hook draft. Unsafe,
  disabled on purpose, kept only for reference. Do not build or run it.
- `core_patterns.json`, `scan_patterns.py`, `probe.ini.example`: early static
  scanner and a config sketch, unused.
- `phase-c-nameprobe-0.1.0` to `0.2.4` DLLs: superseded. 0.2.x redirect the
  UiCommandLoop callsite, which another mod owns in the live game; do not use
  them.

## Next actions

1. Step 1 is DONE (live, Dec 7 2026). No retest needed.
2. Step 2: build the small ItemInfoLookup cross-check probe (call
   ItemInfoLookup `0x140eb4fc0` live for Wood Logs `0x2b0cf1d5`, Stone
   `0x25a43c2f`, Bronze Sword `0x43108313`, Rough Stone Block `0x81ae592d`;
   log debug name `+0x820` and maxStack `+0x14`; compare with the catalog
   table above). Stop and report on any mismatch.
3. Step 3: after step 2, read the EMF documents for method only (see above),
   live-test the `inventory_actions` hook, and build the write.
