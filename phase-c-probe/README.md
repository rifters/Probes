# Phase C name-reading probe

**The live name probe is experimental.** Version 0.3.0 hooks the entry of
`UiCommandLoop` (RVA `0x00856b60`, build 1317040) with MinHook and always calls
on to the original function. It never touches the single callsite at RVA
`0x008574b4`; in the live game another mod already redirects that call. If
another mod has already placed a jump at the function entry (`E9 rel32`,
`mov rax, imm64; jmp rax`, or `jmp [rip+0]`), that mod stays in the chain and
runs after the probe. Any other entry bytes are refused and left unchanged.

Each call derives `ui = *(app + 0x358e0)` and `client = *(ui + 0x1b8)`. A
separate thread reads the custom string store at `client + 0xf0` and writes the
log. The hook and the chaining were exercised under Wine against generated code
(see Tests). **0.3.0 ran in the game on 2026-12-06 and read chest names**: the
hook fired about 60 times a second, the client resolved once the world loaded,
and the store returned seven names, including the renamed scratch chest. See
`PHASE-D-NOTES.md` for the log. That was one session, and the function entry was
unhooked at the time, so chaining onto another mod's entry hook has only been
tested under Wine. The probe lists strings in the store; it does not yet tie a
string to a particular chest.

**Work in progress:** Phase D (inventory read, then write) has started. The
step 1 read-only probe is `phase-d-invprobe-0.1.0.dll`; see `INVPROBE.md`.
`PHASE-D-HANDOFF.md` is the current specification, including the write method;
`PHASE-D-NOTES.md` records where the work stands and what is next.

## Controller diagnostic

`src/diagnostic.c` is a separate, minimal controller-loaded diagnostic. It
starts a worker after DLL load, records the game PE timestamp, scans a copy of
the loaded executable's `.text` for three signatures, and reports whether the
six Quick Deposit registry-capture systems are present and call `ViewInit`. It
does **not** install hooks, inspect chest contents, or modify game memory. Other
mods may already have patched a signature, so a missing match is not by itself
proof of a game update. The diagnostic does not read chest names and cannot
satisfy the Phase C live name-reading gate.

Build it with `build-diagnostic.cmd` and a Windows x64 MinGW GCC toolchain. The
diagnostic writes `phase-c-diagnostic.log` beside its DLL. To load it, add a
separate block to the controller configuration:

```ini
[mod]
path = phase-c-diagnostic.dll
id = phase-c-diagnostic
```

On the next launch, the controller blocks the unfamiliar DLL and prints a
binary-specific approval block in `controller-report.txt`. After reviewing it,
paste that block into `controller-registry.ini` and relaunch. Check both the
controller report and the diagnostic log; keep existing controller entries.

This is a new implementation. The original Phase C scanner and probe source referenced in the old plan are unavailable, so this project does not reuse or depend on missing artifacts.

## Purpose

The goal is to read a known chest's name in Enshrouded build 1317040 without
changing inventories or saved game state. Version 0.3.0 reads the client string
store after capturing the app argument at the `UiCommandLoop` entry.

The planned probe needs to:

1. Locate and safely obtain the client and the appropriate ECS registry.
2. Discover a chest entity and read its `CustomPlayerString` ID.
3. Resolve that ID in the client string store and log the matching name.

Client capture is implemented in `src/nameprobe.c` with an entry hook, which
patches process code. Chest discovery and registry selection (the six `ViewInit`
callers, `GetEntity`, `GetEntityComponent`) remain unimplemented.

## Live gate

The probe is complete only after it resolves at least one known chest `stringId` to readable text on build 1317040.

No ECS write or catalog operation is included in this project.

## Files

- `core_patterns.json` — reference patterns for build 1317040; not guaranteed to match future builds.
- `scan_patterns.py` — static scanner for the game executable.
- `src/string_store.h` and `src/string_store.cpp` — bounded single-ID resolver,
  isolated from live process access. Not yet connected to the prototype.
- `src/chest_name.h` and `src/chest_name.cpp` — experimental candidate matching
  for supplied ECS component values. Multiple matches are rejected. A single
  match still needs live validation.
- `src/ecs_candidates.h` and `src/ecs_candidates.cpp` — experimental component
  value collection from an already-identified entity record, using callbacks.
  Live game-function adapters and registry selection are not implemented.
- `src/probe_snapshot.h` and `src/probe_snapshot.cpp` — combines the isolated
  base, ECS, and name readers when supplied with a stable live-context adapter.
- `src/base_candidates.h` and `src/base_candidates.cpp` — experimental base
  container-list reader based on Quick Deposit's older layout. Its results are
  only candidates, not verified chests; plain chests can be missing from the list.
  The offsets and list completeness remain unverified on build 1317040.
- `tests/string_store_test.cpp` — synthetic memory tests for the resolver.
- `tests/base_candidates_test.cpp` — synthetic memory tests for the base reader.
- `tests/ecs_candidates_test.cpp` — synthetic ECS component collection tests.
- `tests/probe_snapshot_test.cpp` — synthetic end-to-end snapshot tests.
- `src/probe.cpp` — incomplete, unsafe native DLL draft; do not run.
- `build.cmd` — intentionally disabled.
- `src/diagnostic.c`, `src/pattern_scan.c` — separate read-only diagnostic.
- `src/nameprobe.c` — the name probe: hook detour, store reader, log.
- `src/code_memory.c` — non-faulting memory copy and executable-address check.
- `src/invprobe.c`, `build-invprobe.cmd`, `INVPROBE.md` — the Phase D step 1
  read-only inventory probe.
- `src/ecs_snapshot.c`, `src/inventory_layout.c` — entity table reader and
  inventory link and slot helpers, with host tests.
- `src/callsite_redirect.c` — used by the inventory probe:
  redirects `call rel32` sites through a nearby relay and keeps a call another
  mod already redirected in the chain.
- `src/fault_guard.c` — used by the inventory probe: runs a
  game function so that a fault fails the call instead of crashing.
- `src/direct_hook.c` — installs the `UiCommandLoop` entry hook through MinHook
  and keeps a recognized existing hook in the chain.
- `src/entry_guard.c`, `tests/entry_guard_test.c` — classifies the bytes at the
  function entry; anything unrecognized is refused.
- `src/client_chain.c`, `tests/client_chain_test.c` — guarded app-to-client
  resolution and synthetic tests.
- `build-diagnostic.cmd` — diagnostic-only build command.
- `probe.ini.example` — proposed configuration, not yet implemented.
- `NAMEPROBE.md` — install steps and log guide for version 0.3.0.
- `dependencies.lock`, `MINHOOK-LICENSE.txt` — pinned MinHook commit and its
  license, which ships with the DLL.
- `build-nameprobe.cmd` — builds the versioned x64 name-probe DLL.

## Tests

Host-side, any C compiler: `tests/entry_guard_test.c`, `tests/client_chain_test.c`,
and `tests/pattern_scan_test.c`, each with the matching file in `src/`.

Windows or Wine, linked with the pinned MinHook sources:

- `tests/invprobe_host_windows_test.c` runs the inventory probe built with
  `-DPHASE_D_TEST_HOST` against a simulated registry, chest and player.
- `tests/callsite_redirect_windows_test.c` redirects generated calls: plain,
  already redirected by another hook, not a call, and leading into data.
- `tests/fault_guard_windows_test.c` runs calls that fault at several depths
  and checks the caller's state survives.
- `tests/direct_hook_windows_test.c` hooks generated code that starts with the
  `UiCommandLoop` prologue: unhooked, behind each recognized foreign jump, with
  unknown bytes, and with a jump into non-executable memory.
- `tests/probe_host_windows_test.c` loads the probe built with
  `-DPHASE_C_TEST_HOST` into a simulated host (modes `clean`, `chained`,
  `unknown`), runs frames, renames entries, grows the map, and checks the log.

The `PHASE_C_TEST_HOST` build takes its hook target from an environment
variable and skips the game-build check. Never install it in the game.

## Known live offsets

The app UI offset was supplied from build-1317040 executable analysis; the
others come from Quick Deposit's older build. The 0.3.0 run read names through
all of them, so they hold on build 1317040:

- App UI pointer: `app + 0x358e0`
- UI client pointer: `ui + 0x1b8`
- String store: `client + 0xf0`
- Capacity pointer/field: `store + 0x1a0`
- Occupancy pointer: `store + 0x198`
- Key array: `store + 0x1b8`
- Entry array: `store + 0x1d0`
- Entry text pointer: `entry + 0x18`
- Entry text length: `entry + 0x20`
