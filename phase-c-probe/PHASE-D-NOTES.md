# Phase D handoff notes (paused 2026-12-06)

Where the Endless Chests successor work stands, so it can be picked up later.
Game: Enshrouded build 1317040 (PE timestamp 1796228141, image size 44544000).

## Status in one glance

| Phase | State |
|---|---|
| A anchors | done (`phase-a-anchor-verdict.md`) |
| B catalog | route chosen: Kiln `client.json`, 4,386 items |
| C name reading | **done, confirmed in the game** with probe 0.3.0 |
| D step 1, pin the count field (read only) | started: two building blocks written and tested, no probe DLL yet |
| D step 2, id bridge | not started |
| D step 3, write and confirm | not started; must wait for steps 1 and 2 |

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

## Phase D as instructed by the user

Three steps, one at a time, stop and report after each, no fill logic yet.

1. **Pin the count field, read only.** Scratch chest with exactly 7 Wood Logs
   in one slot and 3 Stone in another. Read chest -> InventorySetup ->
   linksEntities -> page entity -> Inventory -> slots[8]. Dump the full bytes of
   both slots. The count field is the offset that holds 7 in one and 3 in the
   other. Also record the other fields (notably `pide`). If no single offset
   holds 7 and 3, stop and report the raw bytes.
2. **Verify the id bridge.** Live `ItemStack.id` must equal the catalog id.
   Cross-check with ItemInfoLookup: debug name at `+0x820`, max stack at `+0x14`.
   Stop on any mismatch.
3. **Write and confirm**, only after 1 and 2 pass. Empty, unnamed scratch chest.
   Write 7 Wood Logs, read back, the user checks in game, then save, reopen,
   quit to menu and reload. Repeat with 1 Bronze Sword and 500 Rough Stone
   Block. Stop on any rejected or reverted write. Clear the chest afterwards.

Anchors (image base `0x140000000`): GetEntityComponent `0x1409b9520`, GetEntity
`0x1409b8fc0`, ViewInit `0x1409ce590`, ItemInfoLookup `0x140eb4fc0`,
UiCommandLoop `0x140856b60`.

Test items from the user (catalog at
`C:\Users\Sobee\AppData\Local\Kiln\catalog\client.json` on the user's PC):

| Item | Debug name | Catalog id | Max stack |
|---|---|---|---|
| Wood Logs | `Material_T1_Wood_Logs` | `0x2b0cf1d5` (722268629) | 250 |
| Bronze Sword | `Weapon_T1_1H_SwordEpic_01` | `0x43108313` | 1 |
| Rough Stone Block | `Block_T1_Stone_Rough_CRAFTING` | `0x81ae592d` | 5000 |
| Stone | to be looked up in `client.json` | unknown | unknown |

## What exists for step 1

Written and passing under Wine, but not yet used by any probe DLL:

- `src/callsite_redirect.c`: redirects `call rel32` sites through a relay
  allocated near the game code. A call another mod already redirected stays in
  the chain. Meant for the six ViewInit call sites below.
- `src/fault_guard.c`: runs a four-argument function so that an access
  violation fails the call instead of crashing the game. Meant for calling
  GetEntity and GetEntityComponent. It abandons the faulting call's frames, so
  it is for these short lookups only, and one thread at a time.
- `src/code_memory.c`: shared non-faulting copy and executable-address check.

Not written. A first draft of an entity-table reader and an inventory layout
helper was interrupted before it was saved; neither is in the repo.

## Proposed design for the step 1 probe (not built, not agreed)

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
   GetEntityComponent through the fault guard. Signatures in Quick Deposit:
   `uint8_t* GetEntity(void* iter, uint32_t id)` with `iter = {desc, 0}` and
   `*(desc + 0x30) = registry`;
   `void** GetEntityComponent(void* out16, void* registry, uint16_t* type, uint32_t id)`,
   component data is `*result`.
4. Find the Wood Logs slot by its id rather than by trusting a layout: look for
   an Inventory component holding `0x2b0cf1d5`, then dump the whole page as raw
   bytes, plus the Stone slot. The 7-and-3 offset falls out of the bytes.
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

## Risk to settle before step 3

Quick Deposit never writes inventory components. Its source says it moves
items by sending UI commands "so the host validates and performs every
transfer". The registry reachable from the client may be a copy the host
overwrites, in which case a raw component write would show up and then revert,
or never persist. Step 3 is the test for that. If it reverts, the write path has
to go through the game's own transfer command instead (UiDispatch, command
`0x2c`), which is a different piece of work.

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

1. Agree the step 1 design above, or change it.
2. Write the entity-table reader and slot dump, with host tests.
3. Build a step 1 probe DLL, test it under Wine against a simulated registry,
   then hand it over with install steps.
4. The user sets up the 7 Wood Logs and 3 Stone chest, runs it, sends the log.
5. Look up Stone's catalog id in `client.json` for step 2.
