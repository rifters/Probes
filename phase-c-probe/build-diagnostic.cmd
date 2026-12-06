@echo off
setlocal
where x86_64-w64-mingw32-gcc >nul 2>nul
if errorlevel 1 (
    echo ERROR: x86_64-w64-mingw32-gcc is required.
    exit /b 1
)
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror -shared -static-libgcc ^
  "%~dp0src\diagnostic.c" "%~dp0src\pattern_scan.c" ^
  -o "%~dp0phase-c-diagnostic-0.1.7.dll"
exit /b %errorlevel%
