# How Quick Deposit reads a chest's custom name — source analysis

**Scope:** Analysis only. Read QD's open source and report what it does. No code written, no build, no probe implementation, no build steps.

**Sources read:** `greeneye0/enshrouded-quick-deposit` on GitHub at commit `1536285b0274` (2026-11-16, "Chain onto foreign hooks on ItemInfoLookup; fix 16-byte component slot" — Eric's merged PR #2). The repo's `mod.json` says version **1.3.26**. The released QD is **1.3.28** (Nexus, Dec 3, 2026); its source is not public. See the version caveat in §7. Behaviour reference: `INSTALL.txt` from the 1.3.28 zip (read at `/tmp/qd1328/INSTALL.txt`).

**Files examined:** `src/inventory.cpp`, `src/inventory.h`, `src/client.cpp`, `src/client.h`, `src/match.cpp`, `src/match.h`, `src/scan.cpp`, `src/scan.h`, plus grep of `src/keep.cpp`, `src/host.cpp`, `src/arealoot.cpp`, `src/station.cpp` (no `CustomName` hits there).

---

## 1. The mechanism, in short

QD reads a chest's custom name in three steps, all inside `src/inventory.cpp` / `src/client.cpp`:

1. **Get the client object.** QD hooks the game's per-frame UI loop (`UiCommandLoop`, found by byte pattern). Each frame it derives the client from the app object: `client = *(*(app + 0x352a0) + 0x1b8)` (`ClientFromApp`, `client.cpp:208`).
2. **Get the chest's CustomPlayerString component.** QD learns the game's ECS registry by hooking `ViewInit` (only the calls made from six named client systems, not the function itself). It reads the entity's component-type list via `GetEntity`, then reads each component's data via `GetEntityComponent`. The CustomPlayerString component's 8 bytes are a 64-bit custom string id. QD does **not** hardcode which component type that is: it tries each of the entity's component types, keeps the first whose 8 bytes resolve as a string id, and caches that type number (`g_typeCustomName`) for later (`CustomName`, `inventory.cpp:988`).
3. **Resolve the id to text through the client's custom string store.** The store pointer sits at `client + 0xf0`. The store is a hash map: occupancy bits at `+0x198`, capacity at `+0x1a0`, 64-bit keys at `+0x1b8`, entry pointers at `+0x1d0`; an entry holds the text pointer at `+0x18` and its length at `+0x20` (`FindCustomString`, `inventory.cpp:967`). QD scans the map for the id and copies the text out.

The name is then used as a plain C string by the deposit planner in `client.cpp` (see §4). The name read does **not** go through `ItemInfoLookup` — that hook exists only to learn the item database for item info (see §5).

---

## 2. The name read: `CustomName` + `FindCustomString`

`inventory.h:91-93` states the contract:

```cpp
// The name a player gave the entity in game (CustomPlayerString, resolved through the
// client's custom string store at client + 0xf0). Returns false if it has none.
bool CustomName(void* client, uint32_t entity, char* out, size_t size);
```

`FindCustomString` (`inventory.cpp:967-984`) — the string-store lookup, with the layout in its comment:

```cpp
// Custom string store (see 140e54bf0): map at store + 0x190 with occupancy bits at +0x198,
// capacity at +0x1a0, 64-bit ids at +0x1b8 and entry pointers at +0x1d0; an entry holds the
// text pointer at +0x18 and its length at +0x20.
const uint8_t* FindCustomString(uint8_t* store, uint64_t id, uint32_t* len)
{
    uint64_t capacity = *reinterpret_cast<uint64_t*>(store + 0x1a0);
    auto* used = *reinterpret_cast<uint64_t**>(store + 0x198);
    auto* keys = *reinterpret_cast<uint64_t**>(store + 0x1b8);
    auto* entries = *reinterpret_cast<uint8_t***>(store + 0x1d0);
    if (!id || capacity > 0x10000 || !used || !keys || !entries)
        return nullptr;
    for (uint64_t i = 0; i < capacity; ++i) {
        if (!(used[i >> 6] >> (i & 63) & 1) || keys[i] != id || !entries[i])
            continue;
        *len = static_cast<uint32_t>(*reinterpret_cast<uint64_t*>(entries[i] + 0x20));
        return *reinterpret_cast<const uint8_t**>(entries[i] + 0x18);
    }
    return nullptr;
}
```

`CustomName` (`inventory.cpp:988-1026`):

```cpp
uint16_t g_typeCustomName = 0; // detected: the component whose 8 bytes are a custom string id

bool CustomName(void* client, uint32_t entity, char* out, size_t size)
{
    if (!g_registry || !client)
        return false;
    __try {
        auto* store = *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(client) + 0xf0);
        if (!store)
            return false;
        uint16_t types[kComponentBits];
        int n = 0;
        if (g_typeCustomName) {
            types[0] = g_typeCustomName;
            n = 1;
        } else {
            n = EntityTypes(g_registry, entity, types, kComponentBits);
        }
        for (int i = 0; i < n; ++i) {
            auto* data = static_cast<uint64_t*>(Component(g_registry, types[i], entity));
            if (!data)
                continue;
            uint32_t len = 0;
            const uint8_t* text = FindCustomString(store, *data, &len);
            if (!text || !len || len >= size)
                continue;
            memcpy(out, text, len);
            out[len] = 0;
            if (!g_typeCustomName) {
                g_typeCustomName = types[i];
                Log("chest names: CustomPlayerString is type %u", types[i]);
            }
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}
```

Key properties of the name read (confirmed from source):

- **The store pointer is a fixed offset from the client object** (`client + 0xf0`). No pattern scan, no G-chain walk — QD already holds the client pointer (see §3), and the store hangs off it.
- **The component type is detected, not hardcoded.** On first use QD enumerates the entity's component types (`EntityTypes`, via `GetEntity` + the archetype bitmask at `record + 0x18`, first 640 bits) and tries each one's 8 bytes as a string id. The first that resolves wins and is cached in `g_typeCustomName`. The header notes type numbers shift when other mods add components, which is why detection is used (same reason the Inventory/InventorySetup/Position types are detected at runtime, not fixed).
- **The component data is a single 64-bit id.** `Component()` returns the component's data pointer via `GetEntityComponent`; `CustomName` reads it as `uint64_t` (`*data`) and passes it to `FindCustomString`.
- **The whole read is guarded.** Every memory access is inside `__try / __except (EXCEPTION_EXECUTE_HANDLER)`, so a bad pointer fails the call instead of crashing.
- **The store map layout is fixed offsets** (occupancy `+0x198`, capacity `+0x1a0`, keys `+0x1b8`, entries `+0x1d0`; entry text `+0x18`, length `+0x20`). The comment cites `140e54bf0` as the reference address (a build-1287369 address; see §6 on build sensitivity).

## 3. Where the client pointer comes from

`client.cpp:14` (header comment):

```
// 140845600 UiCommandLoop(app): runs every frame; client = *(*(app + 0x352a0) + 0x1b8).
```

- `UiCommandLoop` is found by byte pattern at `client.cpp:1748` and hooked (`InstallHook`, 13 bytes) with `UiCommandLoopHook` (`client.cpp:1715`). Every frame the hook runs `g_client = ClientFromApp(app)` (`client.cpp:1722`) before calling the original loop.
- `ClientFromApp` (`client.cpp:208-212`):
  ```cpp
  void* ClientFromApp(void* app)
  {
      void* ui = At<void*>(app, kAppUi);       // kAppUi = 0x352a0
      return ui ? At<void*>(ui, kUiClient) : nullptr;  // kUiClient = 0x1b8
  }
  ```
- The client object is then used with more fixed offsets: `client + 0x47d4e0` → client world, `client + 0x466b44` → local player handle (`kClientWorld`, `kClientPlayer`, `client.cpp:73-74`). The base/chest list is read from the world (`kWorldBases = 0x3ec8`, `ScanBase`, `client.cpp:321-360`).

So QD's name read starts from the **UI loop**, not from the G global. It never walks a G chain: it hooks the per-frame UI function, takes the app → ui → client chain from fixed offsets, and reads the string store off the client.

## 4. Where the registry comes from (the ECS side)

`inventory.cpp:3-10` (header comment):

```
// 1409bab60 ViewInit(iter, view, size): every ECS system calls it at the start of its
//           frame; *( *iter + 0x30) is that system's entity registry. Hooked to collect the
//           registries without scanning memory; the client's is the one that knows both the
//           local player and the base's chests.
// 1409a58c0 GetEntity(iter, id) -> entity record; record + 0x18 -> archetype, whose first
//           640 bits say which component types the entity has.
// 1409a5e20 GetEntityComponent(out, registry, &typeIndex, entity) -> component data.
```

- `ViewInit` is found by pattern (`inventory.cpp:490`) and **not** hooked directly: `RedirectSystemCalls` redirects only the calls to it made from six named client systems (`client_cursor`, `setup_actionbar`, `local_player_ui_render_setup`, `render_collection_models`, `inventory_setup`, `inventory_setup_init`). The comment (`inventory.cpp:515-517`) says why: "ViewInit itself stays as it is (XHL's Area Harvest disassembles it and backs out when it starts with a hook)". Each redirected call runs `ViewInitHook`, which calls `LearnRegistry(iter)` — reading the registry as `*(*iter + 0x30)` — and then the original.
- `Ready()` (`inventory.cpp:570-592`) picks the client registry: the one (of the registries seen so far) in which both the local player entity and a probe chest entity have component types. It then detects the InventorySetup type on the probe chest (`DetectSetupType`) and logs the choice.
- `GetEntity` and `GetEntityComponent` are found by pattern (`inventory.cpp:491-492`) and called directly (not hooked): `Component(registry, type, entity)` calls `getEntityComponent`; `EntityTypes(registry, entity, ...)` calls `getEntity` and reads the archetype bitmask at `record + 0x18`.

## 5. How the name is then used (the three call sites)

`CustomName` is called only from `client.cpp` (grep of `keep.cpp`, `host.cpp`, `arealoot.cpp`, `station.cpp` found no other call sites). All three are in the deposit flow, and all pass the same `g_client`:

| Call site | What it does with the name |
|---|---|
| `ChestLabel` (`client.cpp:270`) | The chest's label. If `CustomName` succeeds, the custom name **is** the label (shown in chat and the report). Otherwise it falls back to what the chest mostly holds ("Wood Logs chest"). |
| `ScanBase` (`client.cpp:400-408`) | The exclusion filter. For each chest in the base: if it has a custom name, leading spaces are skipped, then the chest is **excluded** (left out of the deposit) if the name starts with `--` or is listed in the `excludeChests` ini setting. Excluded names are recorded in `out.excluded` (shown in the report). |
| `PlanTier2` (`client.cpp:839`) | The tier-2 planner reads every chest's name once per pass into `names[c]` (empty string if the chest has no custom name), then scores each candidate chest by `NameScore(names[c], item)`. |

**Rule-3 name match — `NameScore` (`client.cpp:795-825`).** How a chest's name fits an item, in order:

```cpp
int NameScore(const char* chestName, const inv::ItemDesc& d)
{
    if (d.shown[0] && strcmp(d.shown, d.name) != 0 && HoldsText(chestName, d.shown))
        return 1000;
    if (HoldsText(chestName, d.name))
        return 1000;
    if (d.category == kCategoryEquipment && d.equipSlot) {
        for (uint8_t other : inv::TypeSlots())
            if (other != d.equipSlot)
                for (const std::string& name : inv::TypeNames(other))
                    if (HoldsText(chestName, name.c_str()))
                        return 0;
        for (const std::string& name : inv::TypeNames(d.equipSlot))
            if (HoldsText(chestName, name.c_str()))
                return 500;
        for (const std::string& name : inv::TypeNames(0))
            if (HoldsText(chestName, name.c_str()))
                return 100;
    }
    return WordScore(chestName, d);
}
```

- The item's **shown** (localized display) name in the chest name → 1000; else the item's readable name → 1000. (`HoldsText` is a locale-aware substring test: `FindNLSStringEx` with `LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC`.)
- For gear: a chest named for **another** equip slot's type ("Foot Armor" for a helmet) scores **0 — never fits**. Its own slot's type ("Head Armor") → 500. The broad type ("Equippable") → 100.
- Otherwise `WordScore` (`match.cpp`, pure function of the name string): the chest name is split into words (lowercase, ≥3 letters, plural "s" dropped, "chest"/"stuff"/"misc" ignored); a word of the item's own name counts 3, a word only in its asset group/category counts 1; for equipment a chest named for another slot scores 0 outright.

The planner (`PlanTier2`) then picks, per item, the best chest by the configured `tier2Order` — by default item held, then kind fit (`FitByKind`, which takes the `NameScore` as its `name` field), then name, then weapons, then nearest. The `tier2Order` ini setting can reorder these (e.g. `name,item,kind,weapons,nearest` puts chest names first).

## 6. ItemInfoLookup's role — separate path, not the name read

`ItemInfoLookup` is hooked **only to learn the item database**, not to read names:

- `ItemLookupHook` (`inventory.cpp:117-134`) calls the original, then records any non-null `itemDb` it sees into `g_itemDbs` (up to 8). The hook's purpose is stated in the header comment: "Hooked to learn itemDb from the game's own calls (the HUD looks items up all the time)."
- `LookupItem(itemId)` tries each recorded database: `g_originalItemLookup(itemId, db)` → the `ItemInfo` record. `Describe(itemId)` builds the `ItemDesc` from it: category (`+0xcc`), ammo type (`+0xcd`), max stack (`+0x14`), weapon type (`+0xd0`), equip type/slot (`+0xf4`/`+0x104`), and the **debug name** — a BlobString at `+0x820` (int32 relative offset + uint32 length) — from which `PrettyName` derives the readable name (`d.name`, e.g. "Wand Epic Fire").
- The **shown** (localized display) name (`d.shown`) does **not** come from ItemInfoLookup. It comes from the game's localized-text lookup `LocaText` (`LookupShown`, `inventory.cpp:376-395`): the 16-byte text key at `ItemInfo + 0x48` is hashed with FNV-1a32 and passed to `LocaText`, which returns `{utf8, length, fnv1a64}`. `LocaText` itself is found by pattern, and its root pointer is recovered by scanning the function for a `mov rax, [rip + root]` followed by the `mov [rbp+0xe8], rdi; mov rcx, [rax+0xd0]` tail. Markup (`<lorename>…</lorename>`) is stripped for display.
- The equipment type names ("Head Armor", "Shield", "Equippable") are **fixed text ids** (`kTypeNameIds`, `inventory.cpp:1200-1211`, noted as "build 1273043; the ids are the same in every language"), resolved through the same `LocaText`.

So there are two distinct name-related paths in QD, and they must not be conflated:

| Path | What it reads | How | Used for |
|---|---|---|---|
| Chest custom name | The player's renamed-chest text | `CustomName`: ECS component → 64-bit string id → client string store at `client + 0xf0` | Rule-3 name match, `--` skip, chest labels |
| Item shown name | The game's localized display name of an item | `LocaText`: FNV-1a32 of the 16-byte key at `ItemInfo + 0x48` | `NameScore` (the item side of the match), chat/report text |

`ItemInfoLookup` itself is strictly **ID → ItemInfo** (signature `uint8_t* (*)(uint32_t itemId, void* itemDb)`, `inventory.cpp:40`). It takes no name parameter and returns no display name. The hook-chaining fix (Eric's merged PR #2, commit `1536285b`) is in `InstallItemLookupHook` (`scan.cpp:196`): if another mod already hooked the function, QD chains onto that mod's jump instead of overwriting it ("ItemInfoLookup already hooked by another mod; chaining onto its jump"), and Kiln's `ItemRegistryFind` being the same function is handled explicitly.

## 7. Addresses, patterns, and build sensitivity

What is pattern-found at runtime (adapts across game builds):

| Function | Pattern (from source) |
|---|---|
| `UiCommandLoop` | `40 53 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 98 00 00 00 48 8D 81 78 4F 03 00` (`client.cpp:1748`) |
| `UiDispatch` | `4C 8B DC 55 56 57 49 8D AB 18 FF FF FF` (`client.cpp:1749`) |
| `ViewInit` | `48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 60` (`inventory.cpp:490`) |
| `GetEntityComponent` | `40 53 48 83 EC 20 48 8B D9 E8 ?? ?? ?? ?? 48 8B C3 48 83 C4 20 5B C3 CC CC CC CC CC CC CC CC CC 4C 8B D1` (`inventory.cpp:491`) |
| `GetEntity` | `40 53 48 83 EC 20 48 8B 01 89 54 24 38 48 8D 54 24 38 48 8B 58 30 48 8D 8B 48 01 00 00 E8 ?? ?? ?? ?? 48 3B 83 58 01 00 00 73 ?? 48 8B 8B 88 01 00 00 48 8D 04 C1 48 85 C0 74 ?? 48 8B 00 48 83 C4 20 5B C3 33 C0 48 83 C4 20 5B C3 CC CC CC CC 40 53` (`inventory.cpp:492`) |
| `ItemInfoLookup` | `89 4C 24 08 48 83 EC 28 85 C9 74 ?? 48 8D 4A 38 48 8D 54 24 30 E8 ?? ?? ?? ?? 48 85 C0 74 ??` (`inventory.cpp:493`) |
| `LocaText` | `48 89 5C 24 10 48 89 74 24 18 55 57 41 55 41 56 41 57 48 8D AC 24 F0 F8 FF FF` (`inventory.cpp:498`), with a fallback that finds the code after a hook (`inventory.cpp:500-502`) |

`FindUnique` (`scan.cpp:108`) returns a match only if the pattern occurs exactly once in the game's `.text` section; if another mod hooked the function first, it finds the function behind the hook jump (`FindBehindHook`). If a pattern is not found, `Init()` logs "signature not found: …" and the affected feature degrades (e.g. without `LocaText`, chat shows internal item names; without the inventory hooks, "only Deposit Stacks will run").

What is hardcoded offsets (build-sensitive, measured on an older build and assumed to hold):

- Client chain: `app + 0x352a0` → ui, `ui + 0x1b8` → client; `client + 0x47d4e0` world, `client + 0x466b44` player handle.
- String store: `client + 0xf0`; map `+0x190` (comment), occupancy `+0x198`, capacity `+0x1a0`, keys `+0x1b8`, entries `+0x1d0`; entry text `+0x18`, length `+0x20`.
- Registry: `*(*iter + 0x30)`; archetype bits at `record + 0x18` (first 640 bits).
- ItemInfo fields: category `+0xcc`, ammo `+0xcd`, max stack `+0x14`, weapon type `+0xd0`, equip type `+0xf4`, equip slot `+0x104`, debug-name BlobString `+0x820`, name text key `+0x48`.
- LocaText root: UI pointer at `*root + 0xd0`; text db at `ui + 0x33ce8`.

The source comments cite build-1287369 addresses (e.g. `1409bab60 ViewInit`, `1409a5e20 GetEntityComponent`, `140e7a870 ItemInfoLookup`, `140845600 UiCommandLoop`, `140851530 UiDispatch`) and build-1269579/1273043 for component types and type-name ids. Those are the build the code was written against, not the current one; the patterns are what make it work on a new build.

**Version caveat (important).** The source read is the GitHub repo at 1.3.26 + PR #2 (Nov 16, 2026). The installed/released QD is 1.3.28 (Nexus, Dec 3, 2026; changelog: "Works with the Enshrouded hotfix of December 3, 2026" and a backpack-rows fix). The 1.3.27/1.3.28 source is not public, so I cannot confirm from source that 1.3.28's name read is byte-identical to what is described here. The 1.3.27/1.3.28 changelogs describe build-compatibility updates and the backpack fix, not a redesign of the name read, and the 1.3.28 INSTALL.txt's rule-3 / `--` behaviour matches the 1.3.26 source exactly — so the mechanism described here is **strongly supported** for 1.3.28, but the claim "1.3.28 uses this exact code" is not confirmed from source.

## 8. What remains unclear

- **Whether the hardcoded offsets held for the Dec 3 hotfix (build 1317040) without change.** QD 1.3.28 works on that build (changelog + Eric's install), so the offsets it needs either held or were updated in the unpublished 1.3.27/1.3.28 source. Which offsets (if any) changed between 1.3.26 and 1.3.28 is **unresolved** from public source.
- **The exact component-type number of CustomPlayerString on the current build.** QD detects it at runtime (first component whose 8 bytes resolve in the store) and logs it ("chest names: CustomPlayerString is type %u"). The number is not in the source and varies when other mods add components. Reading a live `quick-deposit.log` would show it — not done here.
- **The `140e54bf0` reference in the `FindCustomString` comment.** It is cited as the source of the store layout but is a build-1287369 address, not a function name; which game function/structure it points at is **unresolved** from the source alone.
- **Whether QD's name read works on a dedicated server / another player's world.** QD deposits work on servers (it sends UI commands through the client), and `CustomName` reads from the *local* client's string store, so the name it sees is the one the local client knows. No server-side name read is in the source.

## 9. Evidence summary

| Claim | Grade | Evidence |
|---|---|---|
| QD reads a chest's custom name via its `CustomPlayerString` component, resolved through the client string store at `client + 0xf0` | Confirmed from source | `CustomName` (`inventory.cpp:988`), `FindCustomString` (`inventory.cpp:967`), contract in `inventory.h:91-93` |
| The component type is detected at runtime, not hardcoded | Confirmed from source | `CustomName` tries each type, caches the first that resolves (`g_typeCustomName`); log line "chest names: CustomPlayerString is type %u" |
| The client pointer comes from hooking `UiCommandLoop` and walking `app + 0x352a0` → `ui + 0x1b8` | Confirmed from source | `ClientFromApp` (`client.cpp:208`), `UiCommandLoopHook` (`client.cpp:1715`), pattern at `client.cpp:1748` |
| The registry comes from hooking `ViewInit` calls (six named systems only), `*(*iter + 0x30)` | Confirmed from source | `LearnRegistry` / `ViewInitHook` (`inventory.cpp:83-115`), `RedirectSystemCalls` (`inventory.cpp:522`), `Ready()` (`inventory.cpp:570`) |
| The `--` skip and `excludeChests` use the read name | Confirmed from source | `ScanBase` (`client.cpp:400-408`); behaviour in `INSTALL.txt` |
| Rule-3 name match scores the read name against the item's shown/readable name, gear type, "Equippable", then words | Confirmed from source | `NameScore` (`client.cpp:795-825`), `WordScore` (`match.cpp`), `INSTALL.txt` USE section |
| `ItemInfoLookup` is ID → item info only; the name read does not go through it | Confirmed from source | Signature `uint8_t* (*)(uint32_t itemId, void* itemDb)` (`inventory.cpp:40`); `ItemLookupHook` only records `itemDb` (`inventory.cpp:117`) |
| The item's shown (display) name comes from `LocaText`, not from ItemInfoLookup | Confirmed from source | `LookupShown` (`inventory.cpp:376`), `LocaTextFn` (`inventory.cpp:327`), `Describe` (`inventory.cpp:1112`) |
| QD finds its functions by byte pattern (adapts across builds); offsets are hardcoded | Confirmed from source | Patterns in `inventory.cpp:490-493`, `client.cpp:1748-1749`; `FindUnique` (`scan.cpp:108`); offset constants in `client.cpp:73-84`, `inventory.cpp:967` |
| 1.3.28 uses exactly this mechanism | Strongly supported, not confirmed | 1.3.28 source is not public (GitHub stops at 1.3.26); 1.3.27/1.3.28 changelogs describe compatibility updates, and 1.3.28's INSTALL.txt behaviour matches the 1.3.26 source |
| Which (if any) offsets changed between 1.3.26 and 1.3.28 for the Dec 3 hotfix | Unresolved | Not visible in public source |
