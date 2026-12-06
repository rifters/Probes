# Phase D handoff — Endless Chests successor (v2, with the write method and 1317040 addresses)

Paste this to the builder. It replaces the earlier Phase D handoff: the write method is now
specified (the game's InventoryTx transaction, not a raw component write), and the function
addresses have been re-found on build 1317040 by signature scan.

---

## Phase D: Prove the inventory write (Endless Chests successor)

Goal: prove, live on a scratch chest, that a chest can be filled by item name (name → catalog id
→ write), using the game's own inventory transaction. Phase C already works (probe 0.3.0 reads
chest names live from the client string store), so once Phase D proves the write, the full flow
(name → catalog id → write) is unblocked.

### The write method — use the InventoryTx transaction, NOT a raw component write

The EMF inventory docs (matenm/emf-enshrouded, docs/engine_parts/re_inventory_api.md and
inventory_crafting.md) give the write method. Do NOT write the Inventory component memory
directly. A raw write bypasses the pide spawn, the InventoryEmptyState update, and the
knowledge triggers — that is why it would be rejected or reverted. Use the transaction.

Call sequence:
1. Create the tx: InventoryTx_ctor (or inline it — see the ctor note below), then
   InventoryTx_init(tx, setup).
2. Queue the write: addItems(tx, owner, targetSlot, itemId, count, ...).
3. Apply it: InventoryTx_commit (or InventoryTx_rollback on failure).
4. Clean up: InventoryTx_freeArrays.

- addItems only queues op type 0 ("stack put into slot"). Commit applies it. For HasPIDE
  items, commit spawns the pide (createPide).
- The tx object is 0x71B0 bytes. Allocate on the heap, align to 16.
- The setup block is 0xF0 bytes, filled inline from the iterator of the program you hook
  (see "Hook point" below). The fields addItems needs:
  - +0x00 u8 flags (0x01 = PickupEvent popup, 0x04 = InventoryFull, 0x80 = do not merge)
  - +0x08 ProgramContext*
  - +0x10 ItemRegistry*
  - +0x18 BalancingRegistry* (for PIDE items)
  - +0x28 InventorySetup other-entity accessor (read)
  - +0x30 Inventory other-write accessor
  - +0x38 SlotSelection other-write accessor
  - +0x40 ItemState other-write accessor
  - +0x48 OwnerRelationship other-write accessor
  - +0x58 InventoryEmptyState other-write accessor — REQUIRED. Commit rolls back if this
    is NULL and any inventory was touched.
  - +0xA0 PickupEvent writer (for UI popup)
  - +0xA8 InventoryFull writer
  - +0xC0 KnowledgeTriggerQueue* (item "obtained" knowledge)
  - +0xC8 u32 operator entity (receiving player; decides who gets the PickupEvent)
  - +0xCC u32 source entity
- The owner entity can be any entity with an InventorySetup — including a chest — because
  the accessors are other-entity accessors. The operator (setup+0xC8) only decides who gets
  the PickupEvent and knowledge triggers.
- Commit when error==0. Require remaining==0 for all-or-nothing.

### Addresses on build 1317040 (game 1796228141) — use these, NOT the old 1269579 RVAs

Re-found by unique signature match on the 1317040 exe. Cross-check: ItemRegistry_find
landed exactly on the Phase A anchor ItemInfoLookup 0x140eb4fc0.

| Function | VA (1317040) |
|---|---|
| InventoryTx_init | 0x14041e420 |
| addItems | 0x140417740 |
| InventoryTx_commit | 0x140415110 |
| InventoryTx_rollback | 0x14041d430 |
| InventoryTx_freeArrays | 0x1402240e0 |
| putStack | 0x140417d20 |
| GuidToItemId | 0x1402259a0 |
| ItemRegistry_find (= ItemInfoLookup) | 0x140eb4fc0 |
| createPide | 0x140417100 |

addItems signature:
`Result* addItems(Result* out, InventoryTx*, u32 ownerEntity, u64 targetSlotId, u32 itemId, u32 count, OptU32* level, OptU8* rarity, OptF32* fuelPct)`

### Layouts (confirmed by EMF docs, matches the live data)

- ItemStack = {u32 itemId, u32 count, u32 pide} (12 bytes). Count at +4, pide at +8.
- ItemData = {u32 count, u32 pide} (8 bytes).
- Inventory = 8 slots.
- InventorySlotId (u64): low u32 = inventory entity id, byte 4 = slot index 0..7.
- ItemId = FNV-1a-32 over the 16 raw GUID bytes (GuidToItemId).
- ItemInfo: +0x14 maxStackSize u16, +0xcc category, +0x104 equipment, +0x54c pidEntity,
  +0x5d8 flags (bit 1 HasPIDE, bit 2 IsContainer).

### Ctor — candidate only, can be inlined

InventoryTx_ctor is a CANDIDATE only: 0x1412c4550 (entry pattern matches, but the array
setup did not confirm). You do NOT need to call it. EMF notes other callers inline it:
zero the 0x71B0-byte tx, then set up the inline arrays. Confirm the candidate by checking
the tx is zeroed and the arrays are initialised after the call, or inline it.

### Hook point — inventory_actions, not yet pinned

inventory_actions (0x1403fd610 on the old build) is the reference hook point: it runs only
in the server world (host or single player), once per batch of players. Hook it, run your
own loop BEFORE calling the original, and restore the iteration index afterwards
(iter_next leaves it at "end"; the original expects it reset).

It is NOT pinned on 1317040 yet (the old signature matched 0 times; the frame size changed).
To pin it: disassemble a caller of addItems (0x140417740) and look for the 0x1B0-byte
iterator with the accessors from re_inventory_api.md section 1, or hook a different server
program whose iterator holds the same accessors (player_crafting is the named alternative).

### Step order (unchanged)

Work ONE step at a time. Report after each step and wait for the go-ahead before the next.

**Step 1 — pin the count field (read-only, no writes).**
Scratch chest with exactly 7x Wood Logs + 3x Stone. Read Inventory via GetEntityComponent:
InventorySetup → linksEntities → page → Inventory → slots[8]. The count field is the offset
holding 7 in the Wood Logs slot AND 3 in the Stone slot. The EMF layout says count is at
slot offset +4. Confirm it live. Record the pide baseline. STOP if no single offset holds
7 and 3.

**Step 2 — verify the id bridge.**
Live ItemStack.id must equal the catalog id for every item checked. Wood Logs should be
0x2b0cf1d5. Cross-check ItemInfoLookup (0x140eb4fc0): debug name +0x820, maxStack +0x14.
STOP on any mismatch.

**Step 3 — write + confirm (UNNAMED scratch chest, so Endless Chests ignores it).**
Owner = the scratch chest entity (it has an InventorySetup). Target slot = the chest's page
inventory slot (InventorySlotId: page entity id in low u32, slot index 0..7 in byte 4).
Use addItems with the catalog item id and count, then commit (require remaining==0).
Order: 7x Wood Logs first, read back, Eric confirms in-game, persistence across save/reload;
then 1x Bronze Sword; then 500x Rough Stone Block. If a write is rejected or reverted,
STOP and report exactly what was observed.

Test items: Wood Logs (Material_T1_Wood_Logs, id 0x2b0cf1d5, maxStack 250), Bronze Sword
(Weapon_T1_1H_SwordEpic_01, id 0x43108313, maxStack 1), Rough Stone Block
(Block_T1_Stone_Rough_CRAFTING, id 0x81ae592d, maxStack 5000).
Catalog: Kiln catalog client.json, 4,386 items (game svn 1317040).

### Anchors (build 1317040, Phase A)

GetEntityComponent 0x1409b9520, GetEntity 0x1409b8fc0, ViewInit 0x1409ce590,
ItemInfoLookup 0x140eb4fc0.

### Rules

- Hook UiCommandLoop directly at RVA 0x00856b60 (entry hook, chain onto Kiln's hook).
  Do NOT redirect the UiCommandLoop callsite (RVA 0x008574b4) — it is Kiln's.
- Read-only steps stay read-only. No inventory writes until Step 3, and only the ones
  listed there.
- Use the "PC NAME PROBE 2" chest for identification if needed — Endless Chests ignores
  it (the name is not an item name), and it is findable by name.
- Do not over-engineer fault guards for the read-only diagnostic steps — null/capacity
  guarded reads suffice.
