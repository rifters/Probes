# Phase D handoff notes (paused 2026-12-06)

Where the Endless Chests successor work stands, so it can be picked up later.

**Read `PHASE-D-HANDOFF.md` first.** It is the user's current Phase D
specification (v2) and overrides anything here that disagrees with it: the write
goes through the game's InventoryTx transaction, not a raw component write, and
it lists the function addresses for build 1317040. It is stored as supplied.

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
| D step 1, pin the count field (read only) | started: two building blocks written and tested, no probe DLL yet |
| D step 2, id bridge | not started |
| D step 3, write and confirm | not started; method now specified in `PHASE-D-HANDOFF.md`; must wait for steps 1 and 2 |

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
  `7770092688642197248` is "ProbeMagic", and `-8618498106064125245` read as
  unsigned is `9828245967645426371`, "Philotes". The third watch id,
  `771603957609693226`, was not in the store in this session.
- The store is empty when the client first appears and fills a few seconds
  later, so names arrive as `[new]`, not `[baseline]`. A reader must not treat
  an empty store as "no named chests".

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
- The "PC NAME PROBE 2" chest can be used to identify the scratch chest by name.

Stone's catalog id is still to be looked up in `client.json` for step 2.

## What exists for step 1

Written and passing under Wine, but not yet used by any probe DLL:

- `src/callsite_redirect.c`: redirects `call rel32` sites through a relay
  allocated near the game code. A call another mod already redirected stays in
  the chain. Meant for the six ViewInit call sites below.
- `src/fault_guard.c`: runs a four-argument function so that an access
  violation fails the call instead of crashing the game. It abandons the
  faulting call's frames, so it suits short lookups only, one thread at a time.
  The handoff says guarded reads suffice for steps 1 and 2, so treat this as
  optional and leave it out unless a step needs it.
- `src/code_memory.c`: shared non-faulting copy and executable-address check.

Not written. A first draft of an entity-table reader and an inventory layout
helper was interrupted before it was saved; neither is in the repo.

## Proposed design for the step 1 probe (not built, not agreed; predates the handoff)

1. Keep the 0.3.0 entry hook for the client pointer.
2. Learn the ECS registries the way Quick Deposit does: redirect the ViewInit
   calls made by six client systems and record `*(*iter + 0x30)`. Call-site
   RVAs from diagnostic 0.1.6, each an `E8 rel32` to ViewInit:
   `client_cursor` `0x00296e2d`, `render_collection_models` `0x00317af4`,
   `local_player_ui_render_setup` `0x0038d800`, `setup_actionbar` `0x0038dda7`,
   `inventory_setup` `0x0040c22e`, `inventory_setup_init` `0x0040c83a`.
   Quick Deposit redirects these same calls, so expect them to be redirected
   already when it is loaded; that is what the chaining is for.
3. On the game's UI thread, inside the entry hook, call GetEntity and
   GetEntityComponent, with null and capacity checks on what they return.
   Signatures in Quick Deposit:
   `uint8_t* GetEntity(void* iter, uint32_t id)` with `iter = {desc, 0}` and
   `*(desc + 0x30) = registry`;
   `void** GetEntityComponent(void* out16, void* registry, uint16_t* type, uint32_t id)`,
   component data is `*result`.
4. Find the scratch chest, either by its "PC NAME PROBE 2" name or by looking
   for an Inventory component holding Wood Logs (`0x2b0cf1d5`), then dump the
   whole page as raw bytes. The 7-and-3 offset falls out of the bytes.
5. Log raw bytes and candidate offsets; write nothing.

Layout candidates to test, all from Quick Deposit's source for older builds:

- Entity table: map at `registry + 0x148` (occupancy bits `+0x08`, capacity
  `+0x10`, entity ids `+0x28`), records at `registry + 0x188`, archetype at
  `record + 0x18`, whose first 640 bits are the component types. The GetEntity
  pattern contains `+0x148`, `+0x158` and `+0x188`, and Phase A reports that
  pattern matched this build exactly; the other two offsets are unconfirmed.
- InventorySetup: 16 `u32` page entities at `+0`, 16 kind bytes at `+64`
  (kinds 1 to 5). A one-page chest links to itself.
- Inventory: 8 slots of `{u32 itemId, u32 count, u32 pide}`, 12 bytes each,
  count at `+4`. The older chestprobe view was `{id, data}` with the count
  inside `data`. Step 1 decides between them.
- ItemState on the item entity named by `pide`: `+0` page entity and slot,
  `+8` item id, `+0x10` rarity, `+0x11` level.
- Component type numbers shift when mods add components. Detect them at
  runtime; Quick Deposit's defaults (Inventory 283, Position 133) are from
  build 1269579 and must not be hard-coded.
- Player entities use ids 1 to 0x3ff; player id = `(handle & 0x3f) + 1` with
  the handle at `client + 0x466b44`; client world at `client + 0x47d4e0`. Both
  offsets are from the old build and unverified here.

## Write method and what is still open for step 3

An earlier version of these notes drew the write risk from Quick Deposit alone.
That was too narrow. The handoff settles the method from the EMF inventory docs
(`matenm/emf-enshrouded`, `docs/engine_parts/re_inventory_api.md` and
`inventory_crafting.md`): do not write Inventory component memory, because that
skips the pide spawn, the InventoryEmptyState update and the knowledge triggers.
Use the transaction. Addresses, the `addItems` signature, the 0x71B0-byte tx and
the 0xF0-byte setup block are all in `PHASE-D-HANDOFF.md`.

Open before step 3 can be built, as the handoff itself states:

- **Hook point not pinned.** `inventory_actions` (`0x1403fd610` on the old
  build) matched nowhere on 1317040. It has to be found by disassembling a
  caller of `addItems` (`0x140417740`) and looking for the 0x1B0-byte iterator,
  or replaced by another server program with the same accessors
  (`player_crafting`). The setup block is filled from that program's iterator,
  so step 3 cannot run without it. This needs the game executable or a
  read-only diagnostic that lists callers of `addItems`.
- **Constructor is a candidate only.** `InventoryTx_ctor` at `0x1412c4550` is
  unconfirmed. Inline it instead (zero the tx, set up the inline arrays), which
  needs the array layout from the EMF docs.
- **Thread and world.** The transaction runs inside a server-world program, not
  on the UI thread the name probe hooks. Single player hosts that world, but the
  write code has to run from the server program's hook.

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
for d in *.deb; do dpkg -x "$d" wine-root; done
cd wine-root/usr/lib/wine && rm wineserver && ln -s wineserver64 wineserver
cp wine-root/usr/x86_64-w64-mingw32/lib/zlib1.dll \
   wine-root/usr/lib/x86_64-linux-gnu/wine/x86_64-windows/
export WINEPREFIX=$PWD/wine-prefix WINEDEBUG=-all \
       WINEDLLOVERRIDES="mscoree,mshtml=" \
       WINEDLLPATH=$PWD/wine-root/usr/lib/x86_64-linux-gnu/wine
wine-root/usr/lib/wine/wine64 some-test.exe
```

Tests and what they need linked:

| Test | Sources besides the test file |
|---|---|
| `direct_hook_windows_test.c` | `direct_hook.c code_memory.c entry_guard.c` + MinHook |
| `callsite_redirect_windows_test.c` | `callsite_redirect.c code_memory.c` |
| `fault_guard_windows_test.c` | `fault_guard.c` |
| `probe_host_windows_test.c` | none; run with a probe built `-DPHASE_C_TEST_HOST`, modes `clean`, `chained`, `unknown` |
| `entry_guard_test.c`, `client_chain_test.c`, `pattern_scan_test.c` | the matching `src/` file, any host compiler |

All of these passed on 2026-12-06 with the sources in this commit.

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

1. Read `PHASE-D-HANDOFF.md`, then the two EMF inventory documents for method
   only. Their addresses are for build 1269579 and must not be used.
2. Step 1: write the entity-table reader and slot dump with host tests, build a
   read-only probe, test it under Wine against a simulated registry, hand it
   over with install steps.
3. The user sets up the 7 Wood Logs and 3 Stone chest, runs it, sends the log.
   Stop and report.
4. Step 2: look up Stone's id in `client.json`, compare live ids with the
   catalog and with ItemInfoLookup. Stop and report.
5. Before step 3: pin the server program to hook and settle the tx constructor.
