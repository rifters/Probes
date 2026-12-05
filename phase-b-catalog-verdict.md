# Phase B catalog verdict — how a typed chest name becomes an item ID

**Status: ROUTE B DECIDED — the Kiln game-data catalog is the route for "any item named."**
Route C (runtime name lookup) is not viable via any verified mechanism: the game's
item lookup takes an ID and returns info, it does not take a name. Route A (curated
subset, discover IDs live) remains the fallback only. No code was written in this
phase; this is investigation only.

**Date:** Dec 5, 2026
**Scope:** Eric's decision — "any item named", not a curated subset. If he names a
chest after any item, it should fill with that item. The catalog must therefore cover
every item, not a hand-picked list.
**New exe:** `~/workspace/staging/ral-newbuild/enshrouded.exe` (build 1317040).
ItemInfoLookup on the new exe: **0x140eb4fc0** (Phase A, confirmed).

## Route decision

**Use Route B: read the Kiln game-data catalog (`client.json`) at load and build a
displayName → ItemId map from it.** The catalog is a plain JSON file Kiln builds from
the installed game (`kiln catalog build`, ~1 second). Its `sections.items[]` entries
carry exactly the four fields the successor needs, confirmed from Kiln's own source
and schema:

| Catalog field | What it is | Source |
|---|---|---|
| `name` | debugName — the symbolic name (e.g. `Weapon_T1_1H_SwordEpic_01`) | catalog schema: "name = debugName" |
| `id` | ItemId — the game's item id as a `0x%08x` hex string | catalog schema: "id = ItemId"; builder formats it `0x%08x` |
| `guid` | objectId — the item's GUID (lower-case) | catalog schema: "guid = objectId" |
| `displayName` | the en-us display name (e.g. "Bronze Sword") | builder: "displayNames are `en-us`"; wiki `kiln catalog search "bronze sword"` |

The `id` **is** the ItemId — the exact same uint that `ItemStack.id` carries in a
chest (chestprobe 0.1.3 recorded one live: 722268629 = `0x2b0cf1d5`). So the successor's
fill path is: typed chest name → catalog `displayName` (case-insensitive, exact) →
catalog `id` (parse the hex to a uint) → write an `ItemStack` with that `id` into the
chest. No curated subset, no per-item live discovery, no game lookup at runtime.

**One action is needed before the catalog can be used: it does not exist on Eric's PC
yet.** `kiln/catalog/` is empty and `client.json` returns 404 on the file server
(checked Dec 5). It is built on demand by `kiln catalog build` (~1 second, refuses
while Steam is updating, never writes into game folders). That is Eric's step — run
`kiln catalog build` (or `kilnctl`, whichever he uses) — or Kiln builds it when the
datapack generator / VS Code extension asks for it. The file then lives at
`<kiln-data-dir>/catalog/client.json` (find it with `kiln catalog path`; the reader
prefers `client.json`, falls back to `server.json`). The successor reads that JSON
file at load; it does not run under Kiln and does not need Kiln running.

**What remains unresolved:** the `id` ↔ `ItemStack.id` identity is strongly
supported but not yet verified with a matching pair (no real catalog exists on the PC
yet to compare against a chest's live `ItemStack.id`). Phase D verifies it directly:
read `ItemStack.id` from a chest holding a known item, compare it to the catalog `id`
for that item. If they match, the bridge is confirmed; if they do not, the fill path
is reworked before any fill logic is built on it. The other open edge is
display-name collisions (two items sharing one display name) and items with no
`displayName` — see "Design notes for Phase F" below.

## Route B findings — extract the catalog from game data

**Grade: CONFIRMED (as a route).** The catalog exists as a defined, readable format,
and it carries the complete name → ItemId map. The only missing piece is a built
catalog file on Eric's PC, which is one `kiln catalog build` away.

### The format (verified from Kiln's own source)

- **File:** `<dir>/client.json` (preferred) or `<dir>/server.json`; `<dir>` =
  `kiln.catalog.path` | `$KILN_CATALOG` | `~/.local/share/kiln/catalog` (Linux; the
  Kiln data dir on Windows). Source: `tools/vscode/src/core/catalog.ts` (header
  comment + `locateCatalog` + `Catalog.load`).
- **Top level:** `{"format":1, "kind":"kiln.catalog", "generated", "game":{side,
  steamBuild, svn, ...}, "icons": "<dir>"|null, "languages":[...],
  "sections":{...}, "fields":{...}}`. Source: catalog.ts header; confirmed by the
  fixture below.
- **Item entries** (`sections.items[]`): `{"name", "id", "guid", "displayName",
  "description", "kind", "rarity", "generateRarity", "tier", "maxStack", "icon",
  "registered"}`. Required: `name`, `id`, `guid`. `displayName` and the rest are
  optional. Source: `crates/kiln-manage/src/catalog/catalog.schema.json`,
  `sections.items` definition: "keen::ItemInfo resources. name = debugName,
  id = ItemId, guid = objectId." `kind` is `keen::ItemCategory`; `tier` is the
  `T<n>` token of the name; `registered: false` means the ItemRegistry does not
  list the item.
- **Entry identity (builder):** "One entry of a section. `name` (the key mods
  write), `id` (`0x%08x`) and `guid` (lower-case) when the game has them; every
  other field is kept in `extra` (e.g. `displayName`, `description`, `kind`,
  `maxStack`, `icon`)." Source: `crates/kiln-manage/src/catalog/mod.rs`, lines
  84–85. "`displayName`s are `en-us`." (mod.rs line 149 — the game's texts are
  per-language; display names are English.)
- **Lookup:** the catalog is indexed by name (case-sensitive and lowercased), by
  GUID, and by id; search matches "name, display name, id or GUID" case-insensitively
  (mod.rs `find` + search, lines 219–229, 249, 492). The wiki's own example is
  `kiln catalog search "bronze sword" --section items` — display-name search works.
- **C# constants (same data, another shape):** `GameItems.Weapon_T1_1H_SwordEpic_01`
  — hover shows "Bronze Sword (Weapons, …)"; `GameItems.Ids.X` is a uint id;
  `GameItems.Guids.X` is a string guid. Source: frostdev.io/kiln/wiki/catalogs.
  This confirms the uint id in the catalog is the id the game API itself takes
  (`Content.Items.Get(GameItems.Weapon_T1_1H_SwordEpic_01)`).

### A real (fixture) sample

The repo's test fixture (`schema/fixtures/lint/catalog/client.json`) is a valid
format sample but uses fake data (steamBuild `10000001`, fixture names). Real
entries will have real names, ids, GUIDs and display names; the fixture proves the
shape, not the content:

```json
{"format": 1, "kind": "kiln.catalog", "game": {"side": "client", "steamBuild": "10000001", "build": "10000001"},
 "sections": {"items": [
   {"name": "Material_Fixture_Logs", "id": "0x0a000001", "guid": "0000a001-0000-4000-8000-000000000001"},
   {"name": "Material_Fixture_Twigs", "id": "0x0a000002", "guid": "0000a001-0000-4000-8000-000000000002"},
   {"name": "Weapon_Fixture_Sword", "id": "0x0a000003", "guid": "0000a001-0000-4000-8000-000000000003"}
 ]}}
```

Note the fixture entries have no `displayName` — it is optional in the schema, so
some entries (debug/test items, or items whose name comes from a template) may lack
one. Real item entries carry `displayName` (the wiki search and the C# hover both
show it). Items without a `displayName` cannot be matched by a typed display name;
they are reachable only by symbolic name. That is a Phase F design note, not a
blocker.

### The builder (how the catalog is made)

`crates/kiln-manage/src/catalog/mod.rs` (729 lines) is the builder. It reads the
game's own data (kfc / EML data) and localization from the installed game, and
writes the JSON. A build takes about a second; rebuild when `kiln catalog status`
says the game changed. It refuses while Steam is updating and never writes into game
folders. A dedicated server's catalog has no texts or sounds (so use the client
catalog — `client.json` — for display names). The builder also records what it could
not extract in a `problems` list, so a partial catalog is still valid.

### What Route B needs from Eric

- **Run `kiln catalog build`** (once; ~1 second) so `client.json` exists. Then confirm
  the file is there (`kiln catalog path` shows where). After that, the successor reads
  it at load. Rebuild after a game patch (when `kiln catalog status` says the game
  changed) — the successor should re-read it at load, not ship a stale copy.
- Nothing else. The successor does not need Kiln running, does not need a Kiln mod,
  and does not write into the catalog. It only reads the JSON.

### Route B evidence files (saved in this folder)

- `kiln-catalog-reader.ts` — Kiln's own catalog reader (format + locate + load).
- `kiln-catalog-builder-mod.rs` — the catalog builder (entry shape, displayName,
  search, id formatting).
- `kiln-catalog-schema.json` — the catalog JSON schema (items definition).
- `sample-catalog-fixture.json` — the repo's test fixture (format sample, fake data).

## Route C findings — resolve names at runtime via the game

**Grade: NOT VIABLE via any verified mechanism.** No game function that takes a
display name and returns an item ID was found, and the one lookup that exists runs
the other direction.

### ItemInfoLookup is ID → info only (confirmed from Find's source)

Greeneye's Find mod (source in `~/workspace/staging/greeneye-src/find-enshrouded/src/inventory.cpp`)
defines it and hooks it:

```c
// 140e7a870 ItemInfoLookup(itemId, itemDb) -> ItemInfo. Hooked to learn itemDb from the
//           game's own calls (the HUD looks items up all the time).
using ItemInfoLookupFn = uint8_t* (*)(uint32_t itemId, void* itemDb);
```

It takes a `uint32_t itemId` and an `itemDb` pointer and returns an `ItemInfo*`.
There is no name parameter. It cannot do name → ID — it needs the ID first. On the
new exe it is at **0x140eb4fc0** (Phase A, confirmed, exact unique match; I4/I5 agree).

Find hooks it only to **learn the itemDb pointer** ("Hooked to learn itemDb from the
game's own calls") — it records up to 8 itemDb pointers the game itself passes, so
it can call the lookup later with a known database. It never walks the itemDb, and
nothing in Find's source enumerates items from it.

### ItemInfo gives a debug name, not a display name

`Describe(itemId)` in Find's inventory.cpp calls `LookupItem(itemId)` (ItemInfoLookup),
then reads the name at `info + 0x820` — a BlobString (int32 relative offset + uint32
length) — into `d.raw`, then `PrettyName(d.raw, d.name, ...)` to make it readable.
The offsets Find uses into ItemInfo: category +0xcc, ammoType +0xcd, weaponType +0xd0,
maxStack +0x14 (uint16), debugName +0x820.

That name is the **debug name** (symbolic, e.g. `Weapon_T1_1H_SwordEpic_01`),
prettified — not the localized display name ("Bronze Sword"). The display name lives
in the game's localization (loca), not in ItemInfo. So even if the successor could
enumerate item IDs and read their debug names, matching a typed display name would
still need a display-name → debug-name map (localization), which ItemInfo does not
provide. Route C would need that map from somewhere — which is exactly what the
catalog (Route B) already is.

### The other runtime candidates, checked

| Candidate | What it does | Verdict for name → ID |
|---|---|---|
| ItemInfoLookup (0x140eb4fc0) | `uint8_t*(uint32_t itemId, void* itemDb)` → ItemInfo (category, maxStack, debug name at +0x820) | **Cannot** — takes an ID, returns info. No name parameter. |
| Reflection `Res.get` / `Res.each` | Look up ECS/reflection data **by GUID** (SET Lua uses GUIDs; controller+SET probe confirmed) | **Cannot** — needs the GUID first, which is circular for a name lookup. |
| LocaText (U11/U12, 0x140b05320) | Maps a loca key → display text | **Cannot directly** — it is key → text, not text → key. The reverse would need scanning the whole loca table, which is rebuilding the catalog at runtime. The catalog already has a `loca` section (id + text). |
| Enumerating itemDb at runtime | Walk the item database Find learns by hooking ItemInfoLookup | **Unproven and unnecessary** — the itemDb structure is unknown (Find only records the pointer, never walks it), and walking it would yield debug names, not display names. Route B already provides the map. |
| Brute-forcing item IDs | Call ItemInfoLookup for every possible uint32 | **Not viable** — item IDs are sparse (not sequential); the space is 2^32. |
| Endless Chests' own runtime resolution | It resolves display names at runtime (its ini is name-only) | **Unverifiable** — closed source, no mechanism visible. It proves runtime resolution is *achievable*, not that the game exposes a name → ID function. It may use its own extracted table (shipped in the DLL). Either way, Route B provides the map without needing its mechanism. |

### Route C conclusion

There is no verified display-name → item-ID function in the game. The successor does
not need one: the catalog (Route B) supplies the map offline, and ItemInfoLookup
remains useful at runtime for a different job — verifying an item's info (maxStack,
category, debug name) once the catalog has already given the ID. That is a Phase D
cross-check, not a name lookup.

## Fallback — Route A (curated subset, discover IDs live)

**Grade: CONFIRMED as a fallback (proven machinery, but does not meet "any item named").**

Route A is the plan's original v0.1 decision and it still works: Eric names the
items/groups he wants; for each item, its ID is discovered live by putting the item
in a chest and reading `ItemStack.id` back. Chestprobe 0.1.3 (set-3.log, Nov 7,
01:30 EST) proved `ItemStack {id: ItemId, data: ItemData}` is readable from a chest's
Inventory, and recorded a real item id (722268629 = `0x2b0cf1d5`, the magic-pool
fingerprint appearing in both entity 1032's owner page and entity 1035's first page).

What it would cover if B and C both failed: a hand-built name → ID table in the INI,
growing one item at a time as Eric (or Remy) discovers each ID live. It covers
exactly the items someone took the time to discover — a curated subset, not "any
item named". It does not scale to the full catalog, which is why it is the fallback,
not the route. The group definitions (195 `[Groups]` entries in `endless-chests.ini`,
all by display name) are still available to copy for group membership, but each
member item would still need its ID discovered live.

Route A is not needed if Route B works (it does, pending a built catalog file). It
stays as the fallback if the catalog cannot be built or read.

## What Phase C needs from this decision

Phase C (rebuild the name-reading probe) is unaffected by the catalog route — it
reads chest names from the string store via the Phase A anchors, and does not need
item IDs. What travels forward from Phase B:

- **The catalog file** (`client.json`) must exist before the fill logic is built
  (Phase D). Eric's step: run `kiln catalog build`. The successor reads it at load.
- **The id bridge** (catalog `id` == `ItemStack.id`) is verified in Phase D by
  comparing a chest's live `ItemStack.id` for a known item against the catalog `id`
  for that item. That is Phase D's first check, before any write.
- **ItemInfoLookup (0x140eb4fc0)** stays in the toolbox for Phase D: once the
  catalog gives an ID, ItemInfoLookup can verify the item's info (maxStack at +0x14,
  category at +0xcc, debug name at +0x820) before the successor writes it. That is a
  cross-check, not a lookup.
- **Display-name matching** is a Phase F design decision, not a discovery: the
  catalog gives `displayName` (en-us); matching is case-insensitive and exact, same
  as Endless Chests. Collisions (two items, one display name) and items with no
  `displayName` are handled there.

## Grading

| Claim | Grade | Basis |
|---|---|---|
| The Kiln catalog is a JSON file with displayName + id + guid per item | confirmed | Kiln's own reader (catalog.ts), builder (mod.rs), and JSON schema, all read from the repo |
| Catalog `id` is the ItemId (the same uint `ItemStack.id` carries) | strongly supported | Schema: "id = ItemId"; builder formats `0x%08x`; wiki C# `GameItems.Ids.X` is a uint the game API takes. Not yet verified with a matching pair — Phase D does that. |
| Catalog `displayName` is the en-us display name a player types | confirmed | Builder: "displayNames are `en-us`"; wiki `kiln catalog search "bronze sword"`; C# hover shows "Bronze Sword". |
| The catalog does NOT exist on Eric's PC yet | confirmed | `kiln/catalog/` empty, `client.json` 404 via the file server (checked Dec 5). Built by `kiln catalog build` (~1s). |
| ItemInfoLookup is ID → info only, cannot do name → ID | confirmed | Find's source: `uint8_t* (*)(uint32_t itemId, void* itemDb)`; no name parameter. |
| ItemInfo gives a debug name (symbolic), not a display name | confirmed | Find's `Describe`: reads debug name at info+0x820, prettifies it. Display names live in loca, not ItemInfo. |
| No verified display-name → item-ID function exists in the game | strongly supported | ItemInfoLookup, Res.get (GUIDs), and LocaText (key → text) all checked; none takes a display name and returns an ID. Exhaustive proof is not possible from static reading alone, but Route B makes it unnecessary. |
| Route A (curate + discover IDs live) works as a fallback | confirmed | Chestprobe 0.1.3 proved `ItemStack.id` is readable from a chest's Inventory. |
| Route B covers "any item named" | confirmed (pending a built catalog) | The catalog lists every item with displayName + id + guid. Once `client.json` exists, any typed display name resolves. |

## Files

- This verdict: `~/workspace/staging/endless-chests-successor/phase-b-catalog-verdict.md`
- Kiln catalog reader (format + locate + load): `kiln-catalog-reader.ts`
- Kiln catalog builder (entry shape, displayName, search): `kiln-catalog-builder-mod.rs`
- Kiln catalog JSON schema (items definition): `kiln-catalog-schema.json`
- Catalog test fixture (format sample, fake data): `sample-catalog-fixture.json`
- Phase A verdict (anchors): `phase-a-anchor-verdict.md`
- Sources: Kiln wiki `frostdev.io/kiln/wiki/catalogs`; datapack generator
  `frostdev.io/kiln/datapack-generator`; Find's source
  `~/workspace/staging/greeneye-src/find-enshrouded/src/inventory.cpp`
  (ItemInfoLookup signature + hook, `Describe` debug-name read);
  chestprobe set-3.log (ItemStack.id readable, id 722268629).
