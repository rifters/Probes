# Phase A anchor verdict — Find's signature patterns vs Enshrouded build 1317040

**Status: GO — the native route is open.** All five core anchors resolve on the new exe
(G/U1, UiCommandLoop/F4, GetEntityComponent/I2, ViewInit/I1, ItemInfoLookup/I4).
Three supporting anchors do not resolve (DualInventory/F7, TextDialog/U9, EndWidget
call site/U16); none of them is needed for the v0.1 name-reading route, and the
verdict records what that costs. No code was written in this phase; this is a
read-only scan.

**Date:** Dec 5, 2026
**New exe:** `~/workspace/staging/ral-newbuild/enshrouded.exe` — 35,725,896 bytes,
TimeDateStamp 1796228141 (2026-12-02T16:15:41Z), client build 1317040, game build
1796228141, sha256 prefix 12360f808cd3116e. Image base 0x140000000; `.text` VA 0x1000,
VSZ 0x13FCE60, RAWPTR 0x400 — so for bytes in `.text`, RVA = file offset + 0xC00 and
VA = 0x140000000 + RVA. The scan covers the `.text` virtual size, exactly as Find's
own `FindUnique` does.
**Control (old exe):** `~/workspace/staging/qd-check/enshrouded.exe` — 35,476,040 bytes,
stamp 2026-11-04, build 1287369.
**Scanner:** `~/workspace/staging/endless-chests-successor/scan_patterns_new.py`
(a copy of `~/workspace/staging/chestprobe-native/scan_patterns.py` with the exe path
re-pointed at the new exe, and two rip-offset tuples corrected — see "Scanner bug"
below). Raw results: `scan-results-new.json`. Scan log: `scan-new.log`.
Follow-up scripts (relaxed patterns, rip-offset verification, cross-checks):
`followup.py`, `followup2.py`, `followup3.py` in the same folder.

## Headline result

**40 of 43 patterns resolve on the new exe; 3 do not.**

- **36 patterns match exactly once** with the original pattern bytes (moved, new
  addresses below).
- **U1 (G global) holds by consensus:** 439 hits, all resolving to one RIP target
  **0x14287b4c8** — and F2's embedded reference independently resolves to the same
  slot. G moved from 0x14283F4A8 → **0x14287b4c8** (+0x37C20).
- **3 patterns re-found with small constant updates** (relaxed patterns):
  UiCommandLoop/F4, UiDispatch/F5, UiDispatch fallback/F6. The functions are
  identified, but their exact patterns need the updated constants recorded below
  before Phase C uses them.
- **3 patterns not found:** DualInventory/F7, TextDialog/U9, EndWidget call site/U16.
  All three are supporting anchors (chest-window UI, dialog UI); none is a core
  anchor and none is needed for the v0.1 name-reading route (string store + ECS,
  not UI hooks).

## Stop/go call

**GO.** The five core anchors all resolve:

| Core anchor | Old (1287369) | New (1317040) | How found | Grade |
|---|---|---|---|---|
| G global slot (U1) | 0x14283F4A8 | **0x14287b4c8** | 439-hit consensus + F2 confirmation | confirmed |
| UiCommandLoop (F4) | 0x140850770 | **0x140856b60** | relaxed pattern (see below) | strongly supported |
| GetEntityComponent (I2) | 0x1409b2b50 | **0x1409b9520** | exact unique match | confirmed |
| ViewInit (I1) | 0x1409c7b80 | **0x1409ce590** | exact unique match, hit − 12 | confirmed |
| ItemInfoLookup (I4) | 0x140e94470 | **0x140eb4fc0** | exact unique match, hit − 12; I5 − 16 agrees | confirmed |

The native route (read chest names from the string store via the G chain, capture
`app` by hooking UiCommandLoop, read ECS components via GetEntityComponent) is open
on the new build. The two caveats that travel with the GO are: (1) the F4/F5/F6
patterns need their updated constants (below) before Phase C uses them; (2) the
G-chain struct offsets and the string-store map layout are data-layout facts a byte
scan cannot verify — Phase C's live sanity check (a known stringId resolving to
readable text) is still the gate for trusting them, exactly as the plan states.

## Summary table (all 43 patterns)

| ID | Target | Old (1287369) | New (1317040) | Verdict |
|---|---|---|---|---|
| F1 | doPlayStateUi | 0x140c603d0 | 0x140c70b70 | moved (exact) |
| F2 | doPlayStateUi fallback; embeds G | 0x140c603e2 | 0x140c70b82 | moved (exact); rip → G 0x14287b4c8 |
| F3 | SpatialMarkers | 0x140c438f0 | 0x140c515c0 | moved (exact) |
| F4 | UiCommandLoop (start = hit − 13 old) | 0x140850770 | **0x140856b60** | moved (relaxed; start = hit − 18 now) |
| F5 | UiDispatch | 0x14085c7f0 | **0x140862d00** | moved (via F6a; pattern needs constants) |
| F6 | UiDispatch fallback (start = hit − 13) | 0x14085c7f0 | **0x140862d00** | moved (relaxed; hit 0x140862d0d − 13) |
| F7 | DualInventory (chest window fn) | 0x140b9d0f0 | — | **NOT FOUND** (4 unconfirmed candidates) |
| I1 | ViewInit (start = hit − 12) | 0x1409c7b80 | 0x1409ce590 | moved (exact; hit 0x1409ce59c) |
| I2 | GetEntityComponent | 0x1409b2b50 | 0x1409b9520 | moved (exact) |
| I3 | GetEntity | 0x1409b25f0 | 0x1409b8fc0 | moved (exact) |
| I4 | ItemInfoLookup (start = hit − 12) | 0x140e94470 | 0x140eb4fc0 | moved (exact; hit 0x140eb4fcc) |
| I5 | ItemInfoLookup fallback (start = hit − 16) | 0x140e94470 | 0x140eb4fc0 | moved (exact; hit 0x140eb4fd0; agrees with I4) |
| U1 | G global root pointer slot | 0x14283F4A8 | **0x14287b4c8** | moved (439-hit consensus) |
| U2 | Project | 0x140a52450 | 0x140a58fd0 | moved (exact) |
| U3 | BeginWidget | 0x140a3cbd0 | 0x140a436e0 | moved (exact; rip → UiContext 0x14287b428) |
| U4 | EndWidget | 0x140a40080 | 0x140a46b90 | moved (exact) |
| U5 | SetSize (widget) | 0x1411cee50 | 0x1411fda60 | moved (exact) |
| U6 | UiContext getter | 0x140a4a910 | 0x140a51490 | moved (exact); rip → 0x14287b428 (G − 0xA0) |
| U7 | Image (widget image fn) | 0x140a4ba10 | 0x140a52590 | moved (exact) |
| U8 | DrawImage | 0x140a48cf0 | 0x140a4f870 | moved (exact) |
| U9 | TextDialog | 0x140cdda10 | — | **NOT FOUND** (relaxed also 0) |
| U10 | DialogInit | 0x140b23f10 | 0x140b2aa40 | moved (exact) |
| U11 | LocaText | 0x140aff9f0 | 0x140b05320 | moved (exact) |
| U12 | LocaText fallback (start = hit − 18) | 0x140aff9f0 | 0x140b05320 | moved (exact; hit 0x140b05332; agrees with U11) |
| U13 | CloseKeyboard | 0x140fb0730 | 0x140fd4400 | moved (exact) |
| U14 | BeginLabel | 0x140b1da10 | 0x140b241b0 | moved (exact) |
| U15 | EndLabel | 0x140b25160 | 0x140b2bc40 | moved (exact) |
| U16 | Dialog button-row EndWidget call site | 0x140cde73c | — | **NOT FOUND** (relaxed also 0) |
| U17 | FieldState | 0x140b09760 | 0x140b0f2c0 | moved (exact; rip → 0x140ad2a30) |
| U18 | SetEditText | 0x1411ce0f0 | 0x1411fcd00 | moved (exact) |
| U19 | doItemSlot | 0x140c05350 | 0x140c10550 | moved (exact) |
| U20 | NineSlice | 0x140a487e0 | 0x140a4f360 | moved (exact) |
| N1 | Render iterator Next fn | 0x1409c2780 | 0x1409c9170 | moved (exact) |
| N2 | Highlight colour Setter fn | 0x140112ad0 | 0x140114140 | moved (exact) |
| N3 | Instance fn | 0x1400f8420 | 0x1400f9950 | moved (exact) |
| N4 | Palette colour conversion fn | 0x140125b80 | 0x1401274c0 | moved (exact) |
| N5 | Palette call site 1 | 0x140124ab0 | 0x1401263f0 | moved (exact); call → N4 ✓ |
| N6 | Palette call site 2 | 0x140140bf3 | 0x140142503 | moved (exact); call → N4 ✓ |
| N7 | Highlight Create fn | 0x1400fd270 | 0x1400fe980 | moved (exact) |
| N8 | Highlight Transform fn | 0x140117470 | 0x140118b10 | moved (exact) |
| N9 | Highlight Delete fn | 0x1401100a0 | 0x140111710 | moved (exact) |
| N10 | Highlight Bind fn | 0x140112b60 | 0x1401141d0 | moved (exact) |
| N11 | Highlight Upload fn | 0x140115ed0 | 0x140117570 | moved (exact) |

## The three relaxed re-finds (detail)

These are the only patterns whose exact bytes did not match. In each case the
function is identified by a relaxed pattern plus structural evidence; the updated
constants are recorded here so Phase C can use them.

### F4 — UiCommandLoop → 0x140856b60 (strongly supported)

- Exact pattern (`48 81 EC 98 00 00 00 48 8D 81 78 4F 03 00`): **0 hits**.
  The `lea rax,[rcx+0x34F78]` alone also finds nothing — that offset is gone.
- Relaxed pattern (`48 81 EC ?? ?? 00 00 48 8D 81 ?? ?? ?? 00`, i.e. `sub rsp, imm;
  lea rax,[rcx+disp]`): 4 candidates. Only one fits:
  - **0x140856b72** (hit) — bytes `48 81 EC A8 00 00 00 48 8D 81 B8 55 03 00
    48 8B F9 48 8B C8`: `sub rsp,0xA8; lea rax,[rcx+0x355B8]; mov rdi,rcx;
    mov rax,rcx`. The tail (`mov rdi,rcx; mov rax,rcx`) is byte-identical to the
    old UiCommandLoop's tail. Frame grew 0x98 → 0xA8; the game-client offset grew
    0x34F78 → 0x355B8 (+0x640), consistent with the client struct growing.
  - The 18 bytes before the hit are `40 55 53 56 57 41 54 41 55 41 56 41 57
    48 8D 6C 24 E1` — 8 pushes (rbp, rbx, rsi, rdi, r12–r15) then a new
    `lea rbp,[rsp−0x1F]` the old build did not have. So the match point moved
    from function+13 to function+18, and **function start = 0x140856b60**
    (hit − 18). The byte before the start is 0xCC padding, confirming the
    boundary. Old prologue for comparison: `40 53 55 56 57 41 54 41 55 41 56
    41 57` (8 pushes, 13 bytes, no `lea rbp`), then the same `sub`/`lea`/`mov`
    shape.
  - Distance to UiDispatch (0x140862d00) is 0xC18E, vs 0xC080 on the old build —
    the relative layout is preserved.
  - The other three candidates fail: 0x140e18b4e (different region, different
    prologue, disp 0x6FC98); 0x141111712 and 0x141112585 (disp 0x6C8 — far too
    small for a client offset — and in the 0x14111xxxx region with the
    F5c look-alike).
- **Updated F4 pattern for Phase C:** `48 81 EC A8 00 00 00 48 8D 81 B8 55 03 00`
  (or the relaxed form with the frame/offset wildcarded), match point =
  function+18.
- Grade: **strongly supported** (exact pattern missed; identification rests on the
  relaxed match + identical tail + preserved UiDispatch distance + plausible
  offset growth). Not "confirmed" because the exact pattern did not match.

### F5/F6 — UiDispatch → 0x140862d00 (strongly supported)

- Exact F5 pattern
  (`4C 8B DC 55 56 57 49 8D AB 18 FF FF FF 48 81 EC D0 01 00 00`): **0 hits**.
  Wildcarding only the sub amount also finds nothing — the `lea r11` offset
  changed too.
- Relaxed F6 pattern (`48 81 EC ?? ?? 00 00 0F B6 02 48 8B F2 FF C8 48 8B F9`):
  **exactly 1 hit, 0x140862d0d**. The F6 pattern matches at function+13, so
  **function start = 0x140862d00**. The prologue there is
  `4C 8B DC 55 56 57 49 8D AB D8 F9 FF FF 48 81 EC 10 07 00 00 0F B6 02
  48 8B F2 FF C8 48 8B F9` — the same shape as the old F5 prologue
  (`4C 8B DC 55 56 57 49 8D AB 18 FF FF FF 48 81 EC D0 01 00 00`) with the frame
  grown (sub 0x1D0 → 0x710, lea −0xE8 → −0x628) and the F6 tail intact. The
  cross-check F6 − 13 == F5 holds by construction (hit − 13 = the prologue
  start), and the prologue shape confirms it is the same function.
- A looser F5 variant (`49 8D AB ?? FF FF FF` — wildcarding only the lea low
  byte) finds a different function at 0x141114040; that is a look-alike, not
  UiDispatch — its lea offset is in the −0x100..−0x1 range the old pattern
  assumed, while the real UiDispatch's offset grew to −0x628 (second byte F9,
  not FF). Do not use 0x141114040.
- **Updated F5 pattern for Phase C:** `4C 8B DC 55 56 57 49 8D AB D8 F9 FF FF
  48 81 EC 10 07 00 00`. **Updated F6 pattern:** `48 81 EC 10 07 00 00 0F B6 02
  48 8B F2 FF C8 48 8B F9`.
- Grade: **strongly supported** (exact F5 missed; F6a's longer, more specific
  pattern + prologue shape confirm it).

### What the three misses cost

- **F7 DualInventory (chest-window function):** exact pattern 0 hits. A relaxed
  variant (wildcard first byte) gives 4 candidates — 0x140080be1, 0x140449fc6,
  0x140c76431, 0x1410f0b3b — none individually confirmed (all share the push
  sequence, but the following bytes show large-frame functions and no
  distinguishing chest-UI context was established). **Unresolved.**
  Cost for v0.1: none. The successor reads names from the string store and
  writes inventory via ECS; it does not hook the chest-window UI function.
  DualInventory would only matter if a later version hooks chest UI.
- **U9 TextDialog:** exact pattern 0 hits; relaxed (wildcard lea offset) also
  0 hits — the prologue changed beyond the lea constant. **Unresolved.**
  Cost for v0.1: none (dialog UI function, not used by the successor).
- **U16 EndWidget call site:** exact pattern 0 hits; relaxed (wildcard rsp
  offset) also 0 hits — the dialog code layout changed. **Unresolved.**
  Cost for v0.1: none (its cross-check against U4 cannot run, but U4 itself
  resolved and U16 is a dialog-layout anchor, not a name/inventory anchor).

## RIP resolutions (the global hunt, new exe)

| Pattern | Resolves to | Meaning |
|---|---|---|
| U1 (consensus, 439 hits) | **0x14287b4c8** | **G — the global root pointer slot.** All 439 matches agree. |
| F2 (embedded in doPlayStateUi) | **0x14287b4c8** | Same G slot, from inside a different function — independent confirmation. |
| U6 (UiContext getter) | **0x14287b428** | UiContext slot, 0xA0 below G (same offset as old build: 0x14283F4A8 − 0x14283F408 = 0xA0). |
| U3 (BeginWidget) | **0x14287b428** | BeginWidget loads the same UiContext slot — cross-confirms U6. |
| U17 (FieldState) | **0x140ad2a30** | The `lea r9,[rip+disp]` target (in-image .text). |

Client chains (struct offsets from Find's source — **unverified on the new build**,
see caveats):

- UI client: `*(*(G + 0xD0) + 0x38)` with G = `*(0x14287b4c8)`.
- Game client: hook UiCommandLoop (F4, 0x140856b60) to capture `app`, then
  `*(*(app + 0x352A0) + 0x1B8)`. The custom string store hangs off the game client
  at `client + 0xF0`; the store map internals (capacity +0x1A0, occupancy +0x198,
  keys +0x1B8, entries +0x1D0; entry text pointer +0x18, length +0x20) are from
  Find's `inventory.cpp` `FindCustomString`.

## Cross-checks (all passing on the new exe)

- F2 begins 18 bytes after F1 (0x140c70b82 vs 0x140c70b70) — consistent with F1
  being doPlayStateUi's 18-byte prologue and F2 the code right after it.
- F6a − 13 == F5 UiDispatch (0x140862d00) — the prologue shape confirms it.
- U12 fallback − 18 == U11 LocaText (0x140b05320).
- I4 − 12 == I5 − 16 == ItemInfoLookup (0x140eb4fc0).
- N5 and N6 call sites both resolve (call at match+3, target = match + 8 + rel32)
  to N4, the palette conversion function (0x1401274c0) — nativehighlight.cpp's
  own validation.
- U1 consensus: 439 matches, one distinct target (0x14287b4c8); F2 agrees.
- U6 and U3 (corrected) both resolve to 0x14287b428 = G − 0xA0 — the same
  relative layout as the old build (G − 0xA0).

## Scanner bug found and fixed (read this before reusing the scanner)

The Nov 8 `scan_patterns.py` has **wrong rip-offset tuples for U3 and U17** —
both off by one in the same direction. The anchor-scan.md's stated resolutions
were correct, but the script's raw output for those two was not:

- **U3:** the `mov rax,[rip+disp]` starts at match+6, so the disp is at match+9
  and the instruction ends at match+13. The script had (8, 12). With (8, 12)
  the old exe resolves to garbage 0x120cbf6e1 and the new exe to 0x1242171f1
  (both outside the image). With the correct (9, 13): old → 0x14283F408
  (the UiContext slot, matching the anchor-scan), new → **0x14287b428**
  (agreeing with U6).
- **U17:** the `lea r9,[rip+disp]` starts at match+10, so the disp is at match+13
  and the instruction ends at match+17. The script had (14, 18). With (14, 18)
  the old exe resolves to garbage 0x185b09397 and the new exe to 0x185b0ef09.
  With the correct (13, 17): old → 0x140acbd70 (matching the anchor-scan),
  new → **0x140ad2a30** (in-image).
- The other rip tuples (F2, U1, U6) were verified correct: their instructions
  start at match+0, disp at match+3, end at match+7, matching the script's
  (3, 7).
- **The copy in this folder (`scan_patterns_new.py`) has the two tuples fixed
  to (9, 13) and (13, 17), and `scan-results-new.json` was regenerated from the
  fixed scanner** — its U3/U17 rip targets are the correct ones above. The
  original in `~/workspace/staging/chestprobe-native/scan_patterns.py` still
  carries the buggy tuples; do not re-run it for U3/U17 without the fix.
- Consequence for the verdict: the first scan run's U3/U17 rip targets
  (0x1242171f1, 0x185b0ef09) were script artifacts, not false-positive matches.
  Both functions are real matches on the new exe, confirmed by the corrected
  math and (for U3) by agreement with U6.

## What this gives Phase C (and what it does not)

**Pinned on build 1317040 — everything the name-resolution route needs:**

- **G global slot: 0x14287b4c8** (U1 consensus across 439 matches + F2 embedded
  reference agree). From G, the UI client is `*(*(G+0xD0)+0x38)`.
- **UiCommandLoop: 0x140856b60** (F4, relaxed). Hooking it captures `app`, giving
  the game client `*(*(app+0x352A0)+0x1B8)`, and the string store at `client+0xF0`.
- **GetEntityComponent: 0x1409b9520** (I2), with **GetEntity: 0x1409b8fc0** (I3) —
  the ECS component access the probe uses to read a chest's CustomPlayerString
  (its `stringId`) once it has a registry.
- **ViewInit: 0x1409ce590** (I1) — the function whose redirected calls hand Find a
  live ECS registry pointer; the six client systems it redirects are found by name,
  so this step carries over unchanged.
- **ItemInfoLookup: 0x140eb4fc0** (I4/I5 agree) — the item-info lookup Phase B's
  route C would use, if that route is investigated.
- Supporting anchors also unique: doPlayStateUi 0x140c70b70, UiDispatch
  0x140862d00, LocaText 0x140b05320, and the whole UI/native-highlight set.

**Still missing / not statically pinnable (by design, not by failure):**

- **The ECS registry pointer itself.** No static anchor exists; Find captures it at
  runtime from ViewInit-hook arguments. Phase C must do the same — ViewInit and
  the name-based system lookup are both available, so this is a runtime step, not
  a gap.
- **ECS component type indices** (CustomPlayerString, Inventory, InventorySetup).
  They are assigned at startup and differ per session; ecsnames.cpp discovers them
  at runtime from the registry's descriptor table. Nothing to pin in the exe.
- **Struct offsets along the chains** (G+0xD0, +0x38; app+0x352A0, +0x1B8;
  client+0xF0; the store map's +0x190/+0x198/+0x1A0/+0x1B8/+0x1D0 and entry
  +0x18/+0x20). These are data-layout facts from the old-build source that a byte
  scan cannot verify. The behavioral evidence they still hold is that Find's
  current release works on the new build's predecessor; Phase C's first live run
  must still sanity-check the store walk (capacity sane, a known stringId — e.g.
  from chestprobe's SET logs — resolving to readable text) before trusting it.
- **DualInventory (F7), TextDialog (U9), EndWidget call site (U16).** Not found.
  None blocks v0.1 (see "What the three misses cost" above).

## Grading

| Claim | Grade | Basis |
|---|---|---|
| G global slot 0x14287b4c8 | confirmed | 439-hit consensus + independent F2 confirmation |
| UiCommandLoop 0x140856b60 | strongly supported | unique relaxed match, identical tail bytes, preserved UiDispatch distance, plausible offset growth; exact pattern missed |
| GetEntityComponent 0x1409b9520 | confirmed | exact unique match |
| GetEntity 0x1409b8fc0 | confirmed | exact unique match |
| ViewInit 0x1409ce590 | confirmed | exact unique match (hit − 12) |
| ItemInfoLookup 0x140eb4fc0 | confirmed | exact unique match; I4 and I5 agree |
| UiDispatch 0x140862d00 | strongly supported | F6a unique match + prologue shape; exact F5 missed |
| BeginWidget 0x140a436e0 / UiContext slot 0x14287b428 | confirmed | exact unique match; corrected rip math agrees with U6 |
| All other exact-match anchors (31) | confirmed | exact unique match each |
| DualInventory / TextDialog / U16 not found | confirmed (as a negative) | exact pattern 0 hits; relaxed variants also 0 (F7: 4 unconfirmed candidates only) |
| G-chain / string-store struct offsets hold on the new build | unresolved | data-layout facts a byte scan cannot verify; Phase C live sanity check is the gate |
| Address shifts vs old build are non-uniform | confirmed | e.g. G +0x37C20, GetEntityComponent +0x69D0, UiCommandLoop +0x5F0, ItemInfoLookup +0x6CB50 — a flat offset shift could never have substituted for this scan |

## Files

- Verdict (this file): `~/workspace/staging/endless-chests-successor/phase-a-anchor-verdict.md`
- Scanner (fixed tuples): `~/workspace/staging/endless-chests-successor/scan_patterns_new.py`
- Raw results: `~/workspace/staging/endless-chests-successor/scan-results-new.json`
- Scan log: `~/workspace/staging/endless-chests-successor/scan-new.log`
- Follow-ups: `followup.py` (rip-offset verification, first relaxed pass),
  `followup2.py` (F7/U9/U16 relaxed, F4c candidates, F6a prologue, BeginWidget
  sites, N5/N6 call math — note: its N5/N6 call computation was off by one and
  is superseded by followup3.py), `followup3.py` (correct N5/N6 verification,
  old-vs-new F4 prologue, F4 function-boundary confirmation, F7 contexts).
- Sources: `~/workspace/staging/chestprobe-native/anchor-scan.md`,
  `scan-results.json`, `scan_patterns.py` (original; U3/U17 tuples buggy — see above).
