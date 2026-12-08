#!/bin/bash
# Builds the Step 2B diagnostic probe in test-host mode + the Wine test host,
# then runs all three modes (clean, chained, null) under Wine.
# Usage: ./build-idprobe2b-test.sh   (from the idprobe-build directory)
# Requires: x86_64-w64-mingw32-gcc, and the unpacked Wine 9.0 in ./wine-root
# (see PHASE-D-NOTES.md for how wine-root was made).
set -e
cd "$(dirname "$0")"

MINHOOK_DIR="${MINHOOK_DIR:-$PWD/minhook}"
WINE_ROOT="${WINE_ROOT:-$PWD/wine-root}"

if ! command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    echo "ERROR: x86_64-w64-mingw32-gcc is required." >&2
    exit 1
fi
if [ ! -f "$MINHOOK_DIR/include/MinHook.h" ]; then
    echo "ERROR: MinHook headers not found at MINHOOK_DIR=$MINHOOK_DIR." >&2
    exit 1
fi
if [ ! -x "$WINE_ROOT/usr/lib/wine/wine64" ]; then
    echo "ERROR: wine64 not found at $WINE_ROOT/usr/lib/wine/wine64." >&2
    exit 1
fi

echo "== building test probe DLL (PHASE_D_TEST_HOST) =="
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror -DPHASE_D_TEST_HOST \
  -shared -static-libgcc \
  -I"$MINHOOK_DIR/include" \
  src/idprobe2b.c src/direct_hook.c src/code_memory.c \
  src/entry_guard.c src/client_chain.c src/fault_guard.c \
  "$MINHOOK_DIR/src/hook.c" "$MINHOOK_DIR/src/buffer.c" \
  "$MINHOOK_DIR/src/trampoline.c" "$MINHOOK_DIR/src/hde/hde64.c" \
  -o tests/phase-d-idprobe2b-test.dll

echo "== building test host =="
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror \
  tests/idprobe_host_windows_test.c -o tests/idprobe2b_host_test.exe

export WINEPREFIX="$PWD/wine-prefix"
export WINEDEBUG=-all
export WINEDLLOVERRIDES="mscoree,mshtml="
export WINEDLLPATH="$WINE_ROOT/usr/lib/x86_64-linux-gnu/wine"

cd tests
for mode in clean chained null; do
    echo "== Wine test: $mode =="
    "$WINE_ROOT/usr/lib/wine/wine64" idprobe2b_host_test.exe phase-d-idprobe2b-test.dll "$mode"
done
