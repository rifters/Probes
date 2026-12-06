@echo off
setlocal
where x86_64-w64-mingw32-gcc >nul 2>nul
if errorlevel 1 (
    echo ERROR: x86_64-w64-mingw32-gcc is required.
    exit /b 1
)
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror -shared -static-libgcc ^
  "%~dp0src\nameprobe.c" "%~dp0src\callsite.c" "%~dp0src\client_chain.c" ^
  -o "%~dp0phase-c-nameprobe-0.2.4.dll"
exit /b %errorlevel%
