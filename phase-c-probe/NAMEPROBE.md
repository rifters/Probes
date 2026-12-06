# Phase C chest-name probe 0.3.0

A single-player diagnostic for Enshrouded build 1317040, loaded through
RiftedShroudController. It reads the names you gave chests from the game
client's custom string store and writes them to a log beside the DLL. It does
not write inventory, chest, or save data, and it sends nothing anywhere.

## What it changes in the running game

- It hooks the entry of `UiCommandLoop` (RVA `0x00856b60`) and always calls on
  to the original function. This is a 5-byte code patch in the running process,
  made with MinHook (license in `MINHOOK-LICENSE.txt`).
- It does not touch the callsite at RVA `0x008574b4`, which another mod already
  redirects in the live game.
- If another mod already has a jump at the function entry, that mod stays in
  the chain and still runs. Entry bytes the probe does not recognize are left
  alone and the probe stops with `[error]`.

It ran in the game once (2026-12-06) and read chest names; the entry was
unhooked in that session. Chaining onto an entry another mod already hooked is
tested only against generated code under Wine. A crash is possible with any
code hook: test in a scratch world, and do not hot-reload other mods while the
probe is loaded.

## Test steps

1. Back up `controller.ini` and `controller-registry.ini`.
2. Put `phase-c-nameprobe-0.3.0.dll` beside the controller's `dinput8.dll`,
   remove older name-probe DLLs, and replace the old probe entry with:

   ```ini
   [mod]
   path = phase-c-nameprobe-0.3.0.dll
   id = phase-c-nameprobe-0.3.0
   ```

3. Launch once. If the novelty gate blocks the DLL, review its approval block
   in `controller-report.txt`, add it to `controller-registry.ini`, and relaunch.
4. Load a world where at least one chest already has a custom name and stay
   in it for a minute.
5. Rename a scratch chest to something unique such as `PC NAME PROBE 3`, wait
   ten seconds, then exit the game.
6. Send `phase-c-nameprobe.log` from beside the DLL. It lists custom names from
   your world, so review it before sharing. The log is rewritten on each launch.

## Reading the log

Each line confirms one step, in this order:

| Line | What it confirms |
|---|---|
| `[game] timestamp=1796228141 image_size=44544000` | the expected game build |
| `[entry] state=...` | what was at the function entry before hooking |
| `[hook] installed at UiCommandLoop entry` | the hook is in place |
| `[callback] first UiCommandLoop call seen` | the game is calling the hook |
| `[client] ready ...` | `app + 0x358e0` then `ui + 0x1b8` gave a client |
| `[store] ready ... capacity=N` | `client + 0xf0` is non-null and N is 1 to 65536 |
| `[baseline] id=... text=...` | custom strings already in the store (first 64) |
| `[new]` or `[changed]` with your label | the rename was seen live |
| `[live] callbacks=N (+M) ...` every 10 s | the hook is still being called; M stays above 0 in-world |

Success is your existing chest names under `[baseline]` and the renamed label
under `[new]` or `[changed]`.

If it stops earlier:

- `[error] hook not installed: ...` means nothing was patched. The `[entry]`
  line shows the bytes that were found.
- `[wait] hook is installed but UiCommandLoop has not been called yet`, still
  repeating once you are in the world, means the game is not reaching the
  function entry. The likely cause would be the other mod's callsite redirect
  bypassing it.
- `[wait] ...` followed by `[chain] ...` names the first pointer or store
  field that failed, with the values read.
- `[warning] ...` means the store was found but its entries are not readable
  with the old layout.

## Limits

A name showing up in the log shows that the store offset and layout hold on
this build. It does not yet link a name to a specific chest. That needs the ECS
registry (the six `ViewInit` callers, `GetEntity`, `GetEntityComponent`), which
is the next step once this log is confirmed.

## Remove

Exit the game, remove the probe's `[mod]` block from `controller.ini`, and
delete the DLL. The hook exists only in the running process; nothing on disk is
patched.
