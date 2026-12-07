# Step 2 probe build plan — ItemInfoLookup cross-check (phase-d-idprobe-0.1.0)

Pre-planned process for the Phase D Step 2 probe build. Send to Eric for
approval BEFORE any build is attempted. If the build gets flagged or pulled,
this plan is the record of what was intended.

## Goal

Prove the id bridge, second half. Step 1 pinned the count field (+4) live.
The catalog half of Step 2 is already done: the live ids in the Step 1 log
match `client.json` for all four test items. This probe does the remaining
half — call ItemInfoLookup live for those four ids and confirm the debug name
and maxStack match the catalog.

| Item | Live id | Catalog name | maxStack |
|---|---|---|---|
| Wood Logs | `0x2b0cf1d5` | `Material_T1_Wood_Logs` | 250 |
| Stone | `0x25a43c2f` | `Build_TerrainMaterial_T1_Stone` | 1000 |
| Bronze Sword | `0x43108313` | `Weapon_T1_1H_SwordEpic_01` | 1 |
| Rough Stone Block | `0x81ae592d` | `Block_T1_Stone_Rough_CRAFTING` | 5000 |

## Design — new small probe, reuses the proven hook modules

New DLL `phase-d-idprobe-0.1.0.dll`, source `src/idprobe.c` in the Probes
repo (`phase-c-probe/`). It reuses the invprobe's proven modules unchanged:
`direct_hook.c`, `callsite_redirect.c`, `fault_guard.c`, `code_memory.c`,
`client_chain.c`. It does NOT modify the working invprobe 0.1.0.

How it works:

1. Hooks **ItemInfoLookup** at `0x140eb4fc0` (build 1317040, Phase A confirmed,
   exact unique match; I4/I5 agree). Byte-verifies the address at startup the
   same way the invprobe verified GetEntityComponent/GetEntity. If the bytes
   do not match, it logs that and does nothing.
2. **Chains, never overwrites.** If another mod already hooked ItemInfoLookup,
   the probe chains onto that mod's jump (QD's pattern, Eric's merged PR #2).
   Kiln's `ItemRegistryFind` is the same function — the chain handles it.
   It never redirects the UiCommandLoop callsite (RVA `0x008574b4`, Kiln's).
3. **Learns itemDb from the game's own calls.** ItemInfoLookup's signature is
   `uint8_t* (*)(uint32_t itemId, void* itemDb)` (QD `inventory.cpp:40`). The
   probe records the `itemDb` pointer from the game's own calls — the HUD
   looks items up constantly, so a call arrives within seconds of the world
   loading. It never guesses or fabricates an itemDb.
4. Once itemDb is learned, it calls the original ItemInfoLookup for the four
   test ids and logs, for each: the returned ItemInfo pointer (or NULL), the
   **debug name** (BlobString at ItemInfo `+0x820`: int32 relative offset +
   uint32 length, resolved to text) and **maxStack** (u16 at `+0x14`).
5. Compares each debug name against the catalog `name` and each maxStack
   against the catalog `maxStack`, and logs a PASS/FAIL line per item.
6. **Read-only. No inventory writes.** It only reads ItemInfo records.

Stop conditions (the probe stops and reports instead of guessing):

- No game call to ItemInfoLookup arrives (no itemDb learned) — it logs that
  and waits; it does not call the function with a guessed database.
- ItemInfoLookup returns NULL for a test id — logged as a FAIL for that item.
- Any debug name or maxStack mismatches the catalog — logged as FAIL, and
  the run stops for the go-ahead. No Step 3 work starts on a mismatch.

## Build

- Toolchain: MinGW-w64 GCC 13 (`x86_64-w64-mingw32-gcc`), MinHook at the
  commit in `dependencies.lock`. Same build-script pattern as
  `build-invprobe.cmd`.
- Wine tests first, against a simulated game (same harness shape as
  `invprobe_host_windows_test.c`): a chained ItemInfoLookup redirect, a
  lookup that returns NULL, a BlobString debug name, and a maxStack read.
  The DLL is only built after the Wine tests pass.
- Versioned filename: `phase-d-idprobe-0.1.0.dll`, SHA-256 recorded on
  delivery. Zip name carries the version.

## Staging (before the build runs)

1. This plan is committed to `phase-d-wip` first.
2. The probe source (`src/idprobe.c` + build script + Wine test) is committed
   to `phase-d-wip` BEFORE the DLL is built, so the build is reproducible
   and nothing is lost if it gets flagged or pulled.
3. Only then is the DLL built and delivered to the PC Downloads share,
   size-verified, with its SHA-256.

## Live test

Eric runs `phase-d-idprobe-0.1.0.dll` in the game (same install pattern as
INVPROBE.md) and sends the log. Expected log lines: the ItemInfoLookup hook
installed and chained, itemDb learned from a game call, and four PASS lines
(debug name + maxStack matching the catalog). Report after the run and wait
for the go-ahead before Step 3.

## Risks

- The itemDb learning depends on the game calling ItemInfoLookup. QD's source
  says the HUD does this constantly; if no call arrives in the live session,
  the probe reports that and stops — it is a missing precondition, not a
  failure of the bridge.
- The debug-name BlobString layout (`+0x820`, relative offset + length) and
  maxStack (`+0x14`) come from QD's source on older builds. The live run is
  the check: a mismatch is reported as FAIL, not papered over.
- Same flagging risk as the earlier probes (the provider flags hook + read
  techniques). The plan and the source are on the branch first, so a flagged
  build loses nothing.
