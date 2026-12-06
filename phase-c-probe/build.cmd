@echo off
setlocal
echo ERROR: This probe is an incomplete prototype and must not be built or installed.
exit /b 1

set OUT_DIR=build
if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"

clang-cl /nologo /O2 /MT /EHsc /std:c++17 /LD ^
  /I"%~dp0src" ^
  src\probe.cpp ^
  /Fe"%OUT_DIR%\phase-c-nameprobe.dll" ^
  /link /DEF:"exports.def" kernel32.lib user32.lib advapi32.lib
