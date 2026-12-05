# Phase C name-reading probe

**Prototype only: do not build, install, or run the DLL.** The current native
code is incomplete and its hook and shutdown behavior have not been verified.
It does not yet read chest entities or associate names with chests. The static
scanner is separate; its results cannot prove live name reading.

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
changing inventories or saved game state.

The planned probe needs to:

1. Locate and safely obtain the client and the appropriate ECS registry.
2. Discover a chest entity and read its `CustomPlayerString` ID.
3. Resolve that ID in the client string store and log the matching name.

The client/registry acquisition and chest discovery are **not implemented**.
Quick Deposit obtains the client via a UI-loop hook and learns the registry via
redirected system calls; hooking changes process code and requires compatibility
and threading validation even if no game inventory is written. A safer approach
must be established before the prototype is built.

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
- `build-diagnostic.cmd` — diagnostic-only build command.
- `probe.ini.example` — proposed configuration, not yet implemented.
- `controller.ini.example` — future name-probe entry; do not use yet.

## Known live offsets

These are the Phase A/Quick-Deposit offsets and must be sanity-checked live:

- App UI pointer: `app + 0x352a0`
- UI client pointer: `ui + 0x1b8`
- String store: `client + 0xf0`
- Capacity pointer/field: `store + 0x1a0`
- Occupancy pointer: `store + 0x198`
- Key array: `store + 0x1b8`
- Entry array: `store + 0x1d0`
- Entry text pointer: `entry + 0x18`
- Entry text length: `entry + 0x20`
