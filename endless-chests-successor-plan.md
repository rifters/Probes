# Endless Chests successor — BUILD PLAN (plan only, no build)

**Status:** PLAN — for Eric's approval before any build is attempted. Nothing here has been built. Per his builds rule, this plan goes to him first; no build step runs without his go.

**Date:** Dec 5, 2026
**Working title:** RiftedEndlessChests v0.1.0 (final name is Eric's call)
**Target:** a native DLL, hosted by RiftedShroudController as a citizen, that does what Endless Chests does for Eric's own single-player world — name a chest, it fills with the named item/group and refills on withdrawal.

**Scope change — Dec 5, 2026 (Eric, 01:54 EST):** Eric wants **any item named**, not a curated subset. When asked what items/groups the MVP should cover, his answer was "I want any item named" — if he names a chest after any item, it should fill with that item. This changes Phase B: the full-catalog routes (B: extract the catalog from game data; C: resolve names at runtime via the game's own lookup) are now the priority for v0.1, not a v0.2 investigation. Route A (curate a subset, discover IDs live) becomes the fallback if neither B nor C proves out — a curated list that grows over time, not the goal. The rest of the MVP (fill/refill/rename/Empty, INI config, log) is unchanged.

**Catalog built + verified — Dec 5, 2026 (Eric + Remy):** Eric ran `kiln catalog build` (02:13 EST, 1.4 s) after installing the standalone CLI (`kiln-0.2.0-dev.32.18-windows-x86_64.exe`, 30,264,992 bytes, sha256 ce789735…, delivered to PC Downloads; the `kiln` CLI is NOT part of the runtime and is not on PATH — 32.19 ships no Windows CLI exe, 32.18 is the latest that does). Output: `C:\Users\Sobee\AppData\Local\Kiln\catalog\client.json`, **4,386 items**. Remy pulled the file (21,993,555 bytes) and confirmed the format against the real catalog: each item has `name` (debugName), `id` (ItemId as `0x%08x`), `guid`, `displayName`, `kind`, `maxStack`, `rarity`, `tier` — e.g. Bronze Sword = `Weapon_T1_1H_SwordEpic_01`, id `0x43108313`, maxStack 1. Route B is confirmed against live data. **The catalog stays where Kiln put it** (Eric asked Dec 5, 02:13 EST if he should move it — no; the successor reads it from Kiln's catalog folder, which is the location that stays current when he rebuilds after a game update; moving it would make a stale copy). The `id` ↔ `ItemStack.id` identity still needs Phase D's live verification.

**Old solo copy reference — Dec 5, 2026 (Eric):** Eric pointed to `C:\Program Files (x86)\Steam\steamapps\common\Enshrouded\rEMOVED\endless-chests-solo` as another reference. Checked Dec 5: it is the parked **0.3.5-beta** solo copy (mod.json confirms 0.3.5-beta, HipShot808), the one moved to SF/mods/ on Nov 15 when the SF-runtime gate was fixed. Contents: bin/endless-chests-solo.dll, endless-chests.ini + endless-chests.defaults.ini (the [Groups] definitions), README/CONFIG_GUIDE/GROUPS/CHANGELOG/CREDITS, installation.ini (Enabled=1, ExperimentalLiveNames=1), automatic-refill-status.txt (state=conflicting_shroudforge_installation, writes=0 — the parked pre-fix state), and src/mod.lua (a 6-line stub that only declares the native companion and logs a message). No native source — the logic is in the closed DLL. The config/docs match what is already in `~/workspace/staging/ec-solo-docs/`, so this folder confirms the reference set rather than adding new material. Value for the successor: the group definitions and naming syntax (already captured), and the DLL itself as a version reference (0.3.5-beta).

## Why now

- Endless Chests latest is **0.3.7-beta**, uploaded Dec 2, 2026, 1:55 AM UTC (Dec 1, 8:55 PM EST) — the Dec 1 patch build. **There is no Dec 3 update**, and 0.3.7-beta is untested on the Dec 3 hotfix build (checked live via his logged-in Edge, Dec 5, 00:40 EST).
- Eric relies on this mod a lot. If HipShot stops updating, Eric is stuck on the last build that works.
- The successor was never built — it stopped at the probe stage in November because Endless Chests 0.3.5-beta released Nov 8 and worked. The probe work from then is the foundation; this plan finishes it.
- This is insurance, not a rush job: if 0.3.7-beta works on the Dec 3 hotfix (Eric's live test), there is no emergency — the successor is built at a sane pace. If it doesn't work, it jumps the queue.

## Sources this plan is grounded in (read, not assumed)

- Chestprobe findings: `~/workspace/staging/chestprobe-pkg/chestprobe/` (init.lua v0.1.4, README.txt) + daily notes `~/memory/2026-11-07.md` (set-2.log / set-3.log results).
- Anchor scan: `~/workspace/staging/chestprobe-native/anchor-scan.md` + `scan-results.json` + `scan_patterns.py` (Find's 43 signature patterns vs old build 1287369).
- Nameprobe design: `~/memory/2026-11-08.md` (design + dispatch record).
- Endless Chests docs (0.3.5-beta): `~/workspace/staging/ec-solo-docs/` (README.md, CONFIG_GUIDE.md, GROUPS.md, CHANGELOG.md, endless-chests.ini, endless-chests.defaults.ini, build_cheatsheet.py) and the cheat sheet `~/workspace/your_files/endless-chests-cheat-sheet.html`.
- Probe method template: `~/workspace/staging/ral-newbuild/RAL-NEWBUILD-VERDICT.md` (RAL probe) and `~/workspace/staging/controller-set-probe/CONTROLLER-SET-VERDICT.md` (controller + SET probe).
- Build recipe template: RAL 0.1.1 build (cross-compiled clang-cl 21.1.0 + xwin; see `~/workspace/staging/ral-full-push/build/RIFTEDAUTOLOOT-0.1.1-BUILD-README.md`).
- Exes: new `~/workspace/staging/ral-newbuild/enshrouded.exe` (35,725,896 bytes, TimeDateStamp 2026-12-02T16:15:41Z, client build 1317040, game build 1796228141); old control `~/workspace/staging/qd-check/enshrouded.exe` (35,476,040 bytes, stamp 2026-11-04, game build 1793791052).
- Controller: RiftedShroudController v0.1.2-alpha.1 — loads/hosts OK on the new exe, no updates needed (Dec 4 probe).

---

## 1. Goal and MVP scope

### What v0.1 does

A native DLL, loaded by Eric's controller, that watches the chests in his world and:

1. **Reads chest custom names** from the game's string store (the native route — SET Lua cannot see name text, proven Nov 7).
2. **Matches a name** against a small curated catalog: individual item names + a small curated group set (see below). Matching is case-insensitive, exact (no fuzzy), same as Endless Chests.
3. **Fills a recognised named chest** with the matching items, following Endless Chests' layout rules for the covered types: building/decorating/resource/food selections band-fill consecutive slots; arrows and simple utility supplies get one stack per type. Original stack limits are retained.
4. **Refills on withdrawal** — when items are taken out, the missing stacks are topped back up (periodic tick poll in v0.1).
5. **Recognised rename replaces contents** (all contents deleted, including valuables — same warning as Endless Chests: remove valuables first).
6. **Rename to `Empty` clears the chest and stops generation** (anything placed while named `Empty` is also deleted, same as Endless Chests). `Empty Box` is not a command.
7. **Config file (INI)** beside the DLL: the catalog, the group set, aliases (name → item/group), enable/disable. Reloadable while the mod runs.
8. **Log file** beside the DLL: banner with version + live exe TimeDateStamp (so a run proves its build), plus fill/refill/rename events.

### What v0.1 does NOT do (deferred to v0.2+)

- **The full Endless Chests catalog is NOT the MVP.** Endless Chests ships 1,055 groups and 3,781 bindings. v0.1 covers a curated subset only (see below). Growing the catalog is the v0.2 job, once the fill/refill machinery is proven.
- **No gear rarity / unlock / level suffix parsing.** No `Swords Level 52`, no `Swords L52 R`, no `Unlock 0–5`, no rarity suffixes (Common/Uncommon/Rare/Epic/Legendary). Gear in v0.1 is plain item names only, at whatever the item's default is. The suffix grammar is a v0.2 feature.
- **No gem levels** (Gems Level 1–50) and **no spell tiers** (Spells Level 1–8). Gems and spells by plain name only in v0.1, if they are in the curated catalog at all.
- **No Magic chests.** Magic containers stay OFF, matching Endless Chests' default. Ordinary 24/32/40/56-slot storage templates only.
- **No dedicated-server edition.** v0.1 is Solo / single-player only (Eric's own hosted world). A server edition is a separate, later decision.
- **No custom group definitions beyond the curated set.** Aliases (name → existing item/group) are in; inventing new groups from arbitrary members is v0.2.
- **No UI / overlay.** Log file only. A SET-style overlay or in-game panel is out of scope for v0.1.

### The v0.1 curated catalog (Eric picks the exact list)

The catalog is a hand-built list, not the full 1,055 groups. Proposed starting point (Eric edits this — it's his call what he actually uses):

- **Individual items:** the building blocks, common materials, food, and arrows he reaches for most (e.g. Rough Stone Block, Rough Wood Block, the common ores, Wood Logs, Stone, basic food, the arrow types he uses).
- **Groups (small, curated):** a handful of the most-used Endless Chests groups, e.g. `Starter Blocks`, `Stone Blocks`, `Wood Blocks`, `Arrows`, plus whatever he names. The group definitions come from Endless Chests' own `endless-chests.ini` [Groups] section (195 group entries, all by display name) — v0.1 copies a small subset of those definitions, it does not re-derive the whole file.
- **Aliases:** name → item/group shortcuts, same mechanism as Endless Chests (aliases target items or groups, never other aliases).

The exact MVP list is decided in Phase B (below) — Eric names the items/groups he wants, Remy builds the catalog from that list. The catalog lives in the INI, so it can grow without a rebuild.

---

## 2. Phases in order

### Phase A — Re-probe the nameprobe anchors on the new exe (read-only)

**What it does:** Re-run the Nov 8 anchor scan against the new exe (build 1317040) and report drift, same method as the RAL and controller+SET probes: byte-pattern scans of `.text`, old exe as control, per-anchor verdict matched / moved (with new address) / not found, graded confirmed / strongly supported / unresolved.

**Already proven (source):**
- The scanner exists and works: `~/workspace/staging/chestprobe-native/scan_patterns.py` ran all 43 of Find's signature patterns against old build 1287369 — 42 matched exactly once, and the one exception (U1, the G-global consensus pattern) had 426 hits that all resolved to the same RIP target. (`anchor-scan.md`, `scan-results.json`.)
- The anchors that matter for name reading, on the OLD build: G global slot **0x14283F4A8** (U1 consensus + F2 embedded reference agree); UiCommandLoop **0x140850770** (F4, function start = hit − 13); GetEntityComponent **0x1409B2B50** (I2); GetEntity **0x1409B25F0** (I3); ViewInit **0x1409C7B80** (I1, start = hit − 12); ItemInfoLookup **0x140E94470** (I4/I5); DualInventory **0x140B9D0F0** (F7). (`anchor-scan.md` summary table.)
- The chains (from Find's source, via the anchor scan): UI client `*(*(G + 0xD0) + 0x38)`; game client `*(*(app + 0x352A0) + 0x1B8)` where `app` is captured by hooking UiCommandLoop; the custom string store hangs off the game client at `client + 0xF0`; store map internals (capacity +0x1A0, occupancy +0x198, keys +0x1B8, entries +0x1D0; entry text pointer +0x18, length +0x20) are from Find's `inventory.cpp` `FindCustomString`.
- The same probe method just worked twice on this exact new exe (RAL probe Dec 3, controller+SET probe Dec 4) — anchors moved but were found.

**Unknown, and how it is resolved:** Whether each of the 43 patterns still matches on the new exe, and where the anchors moved to. Resolved by running the scan — no guessing. One mechanical note: `scan_patterns.py` has the exe path hardcoded to the old pc-pull exe; pointing it at the new exe is a one-line path change (or a copy with the path edited).

**Produces:** A drift verdict file (same style as `RAL-NEWBUILD-VERDICT.md`) with the new-exe address for every anchor that resolves, and a stop/go call: if the core anchors (G/U1, UiCommandLoop/F4, GetEntityComponent/I2, ViewInit/I1, ItemInfoLookup/I4) all resolve, the native route is open and work continues. If any core anchor does not resolve, work STOPS and the failure is reported to Eric — the native route is blocked until a new way to find that anchor is worked out. No code is written in this phase.

### Phase B — Item catalog: how a name becomes an item (the biggest open question)

**What it does:** Settle the name → item-ID mapping route, and build the v0.1 curated catalog from it.

**Already proven (source):**
- Endless Chests' own catalog is **name-only**. Its `endless-chests.ini` has 195 `[Groups]` entries, every member listed by display name (e.g. `Starter Blocks = Rough Stone Block | Rough Wood Block | Rough Flintstone Block`), and the file contains **zero GUIDs** (grep-verified). So Endless Chests resolves display names to items at runtime through its own internal machinery — machinery we do NOT have source for. The successor cannot copy that mapping from the ini; it needs its own route.
- Item identity IS readable live: chestprobe 0.1.3 (set-3.log, Nov 7, 01:30 EST) proved `ItemStack {id: ItemId, data: ItemData}` is readable from a chest's Inventory, and recorded a real item id (722268629, the magic-pool fingerprint appearing in both entity 1032's owner page and entity 1035's first page). So an item's ID can be discovered by putting the item in a chest and reading it back.
- The group definitions themselves are available to copy: the 195 `[Groups]` entries in `endless-chests.ini` and the 1,055 group names in `GROUPS.md`.

**Unknown — three candidate routes, with trade-offs (do not guess which works):**

| Route | How it would work | Upside | Downside / what must be proven |
|---|---|---|---|
| **A. Curate a subset, discover IDs live** (recommended for v0.1) | Eric names the items/groups he wants. For each item, its ID is discovered live: put the item in a chest, read `ItemStack.id` back (chestprobe proved this is readable). The catalog is a hand-built name → ID table in the INI. | Uses only proven machinery. No game-data parsing. The MVP catalog is small, so the per-item discovery is bounded. | Manual per item. Does not scale to the full 1,055 groups — that is a v0.2 problem, not a v0.1 blocker. |
| **B. Extract the catalog from game data** | Parse the game's item data (kfc / EML data) to build a complete display-name → item-GUID map offline, then ship that map with the mod. | Would give the full catalog in one go. | Unproven: whether a complete name → GUID map can be extracted from the shipped game data, and whether display names in the data match the names players type (localization may sit in a separate table). Needs an investigation step before it can be chosen. |
| **C. Resolve names at runtime via the game** | Look each typed name up through the game's own item lookup (`ItemInfoLookup`, 0x140E94470 on the old build) or reflection (`Res.get` with GUIDs) at runtime. | No shipped catalog at all; always matches the running game. | Unproven: whether the game exposes a display-name → item lookup at all. `ItemInfoLookup` resolves item INFO from an ID — the reverse direction (name → ID) is not established. Needs an investigation step. |

**How it is resolved:** Phase B starts with route A for the MVP (it needs no new machinery), and runs a bounded investigation into routes B and C in parallel: check whether the game's data files yield a name → GUID map, and whether `ItemInfoLookup`/reflection offers a name lookup. The investigation reports what it found; Eric picks the route for v0.2 growth based on that evidence. Route A is the v0.1 decision regardless — the MVP catalog is small enough that live discovery is practical.

**Produces:** The catalog-route decision (A for v0.1; B/C investigation results recorded for v0.2), and the v0.1 curated catalog list — the exact items and groups, chosen by Eric, with their IDs discovered live where route A requires it.

### Phase C — Name reading (rebuild the nameprobe)

**What it does:** Rebuild the name-reading probe from the Nov 8 design, using the Phase A anchors for the new exe, and live-test it: dump the string store and confirm known chest names resolve to readable text.

**Already proven (source):**
- The design exists (`~/memory/2026-11-08.md`): a hookless DLL citizen; a worker thread polls the G-chain until the client resolves, then dumps every occupied custom-string-store slot (id, length, text) to a log beside the DLL, flagging lines whose id matches the chestprobe watch stringIds (candidates 7770092688642197248, −8618498106064125245, 771603957609693226). One harmless export (a version export). Log banner prints the live exe TimeDateStamp so the run proves its build.
- The name question itself is settled: SET Lua sees only the numeric stringId, never text (chestprobe 0.1.2, set-2.log, Nov 7, 00:38 EST). The native string-store route is the only way to read names.
- The controller hosting format is confirmed: `controller.ini` takes one `[mod]` block per DLL with `path = <file>`; file order = load order. First launch with a new DLL, the novelty gate blocks it and `controller-report.txt` prints an approval block to paste into `controller-registry.ini`, then relaunch — expected flow, not an error.

**Unknown, and how it is resolved:**
- **Whether the Nov 8 nameprobe build ever completed.** The build was dispatched Nov 8, ~00:05–00:14 EST and was still RUNNING/PENDING at that flush; no delivery or live-test record exists, and no nameprobe source was found in the workspace. Treat the artifact as missing: Phase C rebuilds from the design, it does not reuse a nameprobe that cannot be found. (If the source turns up, it is reused — but the plan does not depend on it.)
- **Whether the G-chain struct offsets still hold on the new build.** The offsets (G+0xD0, +0x38; app+0x352A0, +0x1B8; client+0xF0; store map +0x190/+0x198/+0x1A0/+0x1B8/+0x1D0; entry +0x18/+0x20) are data-layout facts from the old-build source that a byte scan cannot verify. The only evidence they hold is behavioral (Find 1.2.10 works on Eric's client on the old build). They are verified live in this phase by a sanity check: a known stringId from chestprobe (e.g. one of the watch IDs above) must resolve to readable text in the dump. If it does, the chain holds on the new build. If it doesn't, the offsets are re-derived from the live memory layout before proceeding.

**Produces:** A rebuilt name-reading probe DLL for the new exe + a log proving the G chain resolves names on the new build (known stringId → readable text). This is the go/no-go gate for the whole successor: if names cannot be read natively on the new build, the project stops here and that is reported.

### Phase D — Inventory writing (fill a chest)

**What it does:** Verify the ItemStack write format live, then prove a write: fill one scratch chest with a known item and confirm it appears and persists.

**Already proven (source):**
- The contents chain: chest → InventorySetup (`linksEntities[16]`, `linksCategories[16]`, `inventoryFlags`, `genericSlotCount`, `availableSlotCount`, `isInitialized`) → page entities → Inventory (`slots: ItemStack[8]` per page). Proven by chestprobe 0.1.2/0.1.3 reflection dumps (set-2.log, set-3.log, Nov 7).
- Chest shapes: entities 1029 and 1032 are 24-slot chests (2 stacks on the owner page, empty pages); entity 1035 is a 64-slot container, full across 8 pages. Page entities carry Inventory too.
- `ItemStack {id: ItemId, data: ItemData}` — and the count lives inside `data` (chestprobe 0.1.3).

**Unknown, and how it is resolved:**
- **The exact `ItemData` layout, and where the count sits.** Chestprobe 0.1.4 shipped to read `data.*` and pin the count field, but its log was never received — the counts read was never confirmed. Resolved live in this phase: a chestprobe-style read of a chest with known contents (e.g. exactly 7 of one item) pins which `data` field carries the count, before anything is written.
- **Whether a write through the ECS components is accepted and persists.** Not proven until tried. Resolved by a write test on a scratch chest (not a chest Eric cares about): write one stack, confirm it appears in-game, confirm it is still there after a save/reload. If the write is rejected or reverted, the write path is reworked (e.g. write through the game's own inventory functions instead of raw component writes) before the fill logic is built on top of it.

**Produces:** The confirmed `ItemStack`/`ItemData` write format + a write proof (one scratch chest filled and persisting). No fill/refill logic is built until the write itself is proven.

### Phase E — Refill trigger (how it notices a withdrawal)

**What it does:** Decide and implement how the mod notices items were taken and tops them back up.

**Already proven (source):**
- Endless Chests' observable behaviour (CONFIG_GUIDE.md): "Normal refill preserves unrelated occupied slots"; "Moving a supplied stack within its chest does not require another copy"; "Successful ordinary writes remain rate-bounded; busy world reads retry later"; "There is no lifetime refill cap." That behaviour is consistent with a periodic check-and-top-up, not with an instant event response — but the mechanism itself is Endless Chests' internal machinery, which we do not have.
- The game has an event system the native layer can reach: SET's `ecs::findEvents` resolves the event map on the new exe (controller+SET probe), and the RAL probe found event wrappers and hashes in the new exe (e.g. TrashItemEvent 0x248b58ac, PickupItem 0x08775A90, TransferItemToInventoryEvent 0x5215c226). So events exist and are reachable — but no chest-inventory-change event has been identified.

**Unknown — two candidate mechanisms, with trade-offs:**

| Mechanism | How it would work | Upside | Downside / what must be proven |
|---|---|---|---|
| **Poll on a tick** (v0.1 choice) | A worker thread wakes every N seconds, scans the named chests it manages, and tops up any managed slot that is short. Rate-bounded by design. | Simplest. No hook, no event discovery. Matches Endless Chests' observable "rate-bounded writes / retry later" behaviour. Failure mode is benign (a refill is late, never a crash). | Refill is not instant — there is a delay of up to one poll interval after a withdrawal. Poll interval is Eric's call (a config value). |
| **Inventory-change event** (v0.2 optimisation) | Subscribe to a chest-inventory-change event so a withdrawal triggers an immediate top-up. | Instant refill. | Unproven: no such event has been identified for chest inventories. Finding one means more probe work (event-map enumeration), and it is not needed for v0.1. |

**How it is resolved:** v0.1 uses the poll. The event route is investigated only if the poll proves too slow in live use, or as a v0.2 optimisation — it is not a v0.1 gate.

**Produces:** The trigger design (poll interval, which chests are scanned, how a "short" slot is computed) implemented in the DLL.

### Phase F — Config and naming syntax

**What it does:** Define the INI format and the matching rules, following Endless Chests' documented behaviour where it applies to the MVP.

**Already proven (source — CONFIG_GUIDE.md, GROUPS.md):**
- Names ignore ASCII case and surrounding whitespace. Matching is exact; partial names are not fuzzy-matched.
- Recognised renames delete ALL contents (including unrelated valuables) and replace them. First observing an occupied chest during startup does not itself authorise a rename wipe.
- `Empty` clears and stops generation; anything placed inside while named `Empty` is also deleted. `Empty Box` is not a command.
- Config is limited to 128 KiB in Endless Chests; group member and request limits stay bounded. Unknown entries / invalid options pause generation until corrected (Endless Chests' rule — the successor should fail safe the same way: bad config pauses generation, it does not guess).
- Aliases target items or groups, never other aliases. Arbitrary numeric IDs cannot be injected.
- Layout rules for the covered types: building/decorating/resource/food use consecutive equal bands; arrows and simple utility supplies use one stack per type, unused slots stay empty; original stack limits retained; related families stay together.

**Unknown, and how it is resolved:** The exact v0.1 INI layout is a design decision, not a discovery — it is written in this phase, using Endless Chests' `[Options]` / `[DisabledGroups]` / `[DisabledItems]` / `[Aliases]` / `[Groups]` section shape as the template (the same shape Eric already knows from `endless-chests.ini`), and Eric reviews it before the build. The v0.1 config covers: enable/disable, the curated catalog, aliases, disabled items/groups, poll interval. Magic-chest and gear-suffix options are NOT in the v0.1 config (deferred features).

**Produces:** The config spec + a default INI shipped with the mod.

### Phase G — Build, package, deliver, live test (the part Eric approves)

**This is the build step. It does not run until Eric approves this plan.**

**Build process (concrete, same recipe as RAL 0.1.1 — proven Dec 3):**
1. **Toolchain:** LLVM 21.1.0 `clang-cl` + xwin MSVC CRT / Windows SDK on the Linux VM (the wrappers in `/usr/local/bin` point at the LLVM 21.1.0 binaries; the RAL 0.1.1 build used them successfully). Flags: `/O2 /MT /EHsc /std:c++17`, `/LD`. No ImGui, no Vulkan headers — v0.1 has no UI, so those dependencies are not needed.
2. **Source layout:** a single native DLL project (C++17), one DllMain + worker thread, plus a config parser (INI) and a log writer. The source of truth is a new repo/folder for the successor (not mixed into the RAL or controller trees). Suggested layout: `src/main.cpp` (DllMain, worker thread, tick loop), `src/anchors.h` (Phase A addresses), `src/stringstore.cpp` (Phase C name reading), `src/inventory.cpp` (Phase D fill/write), `src/catalog.cpp` + `riftedendlesschests.ini` (Phase B/F catalog and config), `exports.def` (one version export, same shape as nameprobe's `NameProbeVersion`), `build.cmd` (the local build command, same shape as RAL's).
3. **Versioning:** version string `0.1.0` embedded; log banner prints `[RiftedEndlessChests v0.1.0]` plus the live exe TimeDateStamp, so a run proves which build executed. Deliverable zip filename carries the version (`riftedendlesschests-v0.1.0.zip` — the version-in-filename rule).
4. **Verification before delivery:** all exports present; AMD64; version string embedded; the Phase A pattern checks re-run from the edited source against the new exe and all passing (same 58-check style gate as RAL 0.1.1, scoped to this mod's anchors).
5. **Delivery:** the versioned zip + a build README (what changed, how to install, test steps, what is still unproven) PUT to PC Downloads via the file server, verified by download-back hash match. Nothing is installed into the game folder by Remy.

**Eric's install (his step):** drop the DLL into the game folder as a controller citizen (a `[mod]` block in `controller.ini`, `path = <file>`). First launch: the novelty gate blocks it and `controller-report.txt` prints an approval block to paste into `controller-registry.ini`, then relaunch — expected flow, not an error. (Same flow as every other controller citizen.)

**Live test steps (Eric, in order):**
1. Back up the current Endless Chests setup first (so the successor can be removed cleanly if it misbehaves).
2. Launch; check the log banner reads `[RiftedEndlessChests v0.1.0]` with the new exe's TimeDateStamp and no anchor errors.
3. Name a scratch chest with a curated item name; confirm it fills.
4. Take items out; confirm they refill within one poll interval.
5. Rename the chest to a different recognised name; confirm contents are replaced.
6. Rename it to `Empty`; confirm contents are cleared and nothing regenerates.
7. Rename it back to a recognised name; confirm filling resumes.
8. Leave it running for a session and confirm no crashes, no runaway writes, and no interference with un-named chests.

**What happens if the build is flagged:** the RAL 0.1.1 build went through clean on Dec 3, so building is not blocked in general — but a flag on any specific build is possible and has no feedback loop. If this build is flagged, Remy reports it plainly, nothing is delivered, and Eric still has this plan and the probe results. (Same standing as the Dec 3 panel PoC: do not re-attempt a flagged build in another form.)

---

## 3. Risks and unknowns (graded)

| # | Risk / unknown | Grade | Notes |
|---|---|---|---|
| 1 | Find's anchors re-find on the new exe | **Unresolved** (until Phase A runs) | Strongly supported they mostly will — the RAL and SET probes both found their anchors moved-but-present on this same new exe, and Find's patterns are the same family. But not confirmed until the scan runs. Phase A is the gate. |
| 2 | G-chain / string-store struct offsets hold on the new build | **Unresolved** (until Phase C live test) | Old-build facts a byte scan cannot verify. Only behavioural evidence is Find 1.2.10 working on the old build. Verified live by the known-stringId sanity check in Phase C. |
| 3 | Item-catalog route (name → item ID) | **Unresolved** (until Phase B investigation) | The biggest open question. Route A (curate + discover IDs live) is proven machinery and is the v0.1 decision. Routes B (extract from game data) and C (runtime lookup) are unproven and are investigated, not assumed. |
| 4 | ItemStack write format / count field | **Unresolved** (until Phase D) | Count lives inside `data` (chestprobe 0.1.3), but the exact field was never confirmed — chestprobe 0.1.4's log was never received. Pinned live before any write. |
| 5 | Refill trigger mechanism | **Strongly supported** (poll) / **Unresolved** (event) | Poll is simple, needs no discovery, and matches Endless Chests' observable behaviour. An inventory-change event has not been identified; it is a v0.2 optimisation, not a v0.1 gate. |
| 6 | Nameprobe's Nov 8 build outcome | **Unresolved** | Build dispatched Nov 8, still pending at that flush; no delivery or live-test record, no source found in the workspace. Phase C rebuilds from the design; the plan does not depend on finding it. |
| 7 | Endless Chests 0.3.7-beta on the Dec 3 hotfix | **Unresolved** (Eric's live test) | Determines urgency, not the plan. If it works, the successor is insurance built at a sane pace; if it doesn't, it jumps the queue. |
| 8 | Gear / rarity / unlock / level suffix grammar | **Deferred** (v0.2) | Endless Chests' full naming syntax is documented (CONFIG_GUIDE.md) but implementing it is out of MVP scope. Plain names only in v0.1. |
| 9 | A future game patch moving the anchors again | **Confirmed risk** | Every native mod carries this. Mitigation is the same as RAL: anchors are found by byte pattern at load, not hardcoded addresses, so small patches usually survive; a big patch means a re-probe (Phase A again), not a redesign. |
| 10 | The build being flagged | **Unresolved** | RAL 0.1.1 went through clean Dec 3, so building is not blocked in general. A flag on this specific build is possible with no feedback loop; if it happens, it is reported plainly and not re-attempted in another form. |

### What is CONFIRMED (not at risk)

- SET Lua cannot do name-driven refill (stringId only, never text) — chestprobe 0.1.2, set-2.log, Nov 7.
- The contents chain (InventorySetup → linksEntities[16] → page entities → Inventory slots[8]) — chestprobe 0.1.2/0.1.3, set-2.log/set-3.log, Nov 7.
- The anchor-scan method (43 Find patterns, consensus resolution) — anchor-scan.md, Nov 8.
- The controller loads/hosts fine on the new exe with no updates needed — Dec 4 probe.
- The cross-compile build recipe (clang-cl 21.1.0 + xwin) — RAL 0.1.1, Dec 3.
- Endless Chests' naming syntax, groups, and layout rules — its own docs (CONFIG_GUIDE.md, GROUPS.md, endless-chests.ini).

---

## 4. Who does what

### Remy does

- Phase A: re-run the anchor scan on the new exe; deliver the drift verdict.
- Phase B: investigate the catalog routes (B/C); build the v0.1 curated catalog from Eric's list (route A).
- Phase C: rebuild the name-reading probe from the Nov 8 design with the new-exe anchors; verify the string-store chain live.
- Phase D: pin the ItemStack write format live; prove a write on a scratch chest.
- Phase E/F: implement the poll trigger and the config/syntax.
- Phase G: **only after Eric approves this plan** — build the DLL (cross-compile recipe above), verify it, package the versioned zip + build README, deliver to PC Downloads with download-back hash verification.
- Report every phase result plainly, with the evidence grade, and stop at any gate that fails rather than guessing past it.

### Eric does

- **Approves this plan** (or edits it) before any build is attempted. This is the gate.
- **Picks the v0.1 catalog** — the items and groups he actually wants the MVP to cover. (Remy proposes a starting list; Eric edits it.)
- **Live test 0.3.7-beta on the Dec 3 hotfix** — tells Remy whether it works, which sets the urgency.
- **Live tests the probe and the DLL** — nameprobe log check (Phase C), scratch-chest write check (Phase D), and the v0.1 test steps in Phase G (fill, refill, rename, Empty, resume).
- **Installs the DLL** via the controller (novelty-gate approval flow) — Remy does not install into the game folder.
- **Decides the final mod name** (working title here is RiftedEndlessChests) and whether the successor stays private or is ever shared. (His ethic, stated Dec 5: he takes ideas but does not release others' mods; he fixes things and offers the fix to the original author. The successor is his own implementation of an idea, built from his own probes — not a copy of Endless Chests' code, which he does not have.)

### Not in this plan

- No build is attempted until Eric approves the plan.
- No Endless Chests code is used — there is none available (no source; the mod is a closed native DLL). The successor is built from Eric's own probe findings (chestprobe, anchor scan, nameprobe design) plus Endless Chests' public docs for naming syntax and group definitions, which are the user-facing behaviour, not code.
- No change to Endless Chests itself, and no removal of it from Eric's setup until the successor is live-proven. The successor runs alongside it during testing (on scratch chests), and only replaces it when Eric says so.
