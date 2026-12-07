@echo off
setlocal
where x86_64-w64-mingw32-gcc >nul 2>nul
if errorlevel 1 (
    echo ERROR: x86_64-w64-mingw32-gcc is required.
    exit /b 1
)
if not defined MINHOOK_DIR (
    echo ERROR: MINHOOK_DIR must point to the pinned MinHook checkout in dependencies.lock.
    exit /b 1
)
if not exist "%MINHOOK_DIR%\include\MinHook.h" (
    echo ERROR: MinHook headers not found at MINHOOK_DIR.
    exit /b 1
)
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror -shared -static-libgcc ^
  -I"%MINHOOK_DIR%\include" ^
  "%~dp0src\invprobe.c" "%~dp0src\direct_hook.c" "%~dp0src\code_memory.c" ^
  "%~dp0src\entry_guard.c" "%~dp0src\client_chain.c" ^
  "%~dp0src\callsite_redirect.c" "%~dp0src\fault_guard.c" ^
  "%~dp0src\ecs_snapshot.c" "%~dp0src\inventory_layout.c" ^
  "%MINHOOK_DIR%\src\hook.c" "%MINHOOK_DIR%\src\buffer.c" ^
  "%MINHOOK_DIR%\src\trampoline.c" "%MINHOOK_DIR%\src\hde\hde64.c" ^
  -o "%~dp0phase-d-invprobe-0.1.0.dll"
exit /b %errorlevel%
