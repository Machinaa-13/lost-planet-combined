@echo off
rem Installs Lost Planet Combined into game\LP2. Records every file it adds in LPC.installed so
rem uninstall.bat can put the folder back exactly as it was. Never touches D:\Steam.
setlocal
cd /d "%~dp0"
set GAME=%~dp0..\..\game\LP2
if not exist "%GAME%\LP2DX11.exe" (echo game\LP2\LP2DX11.exe not found & exit /b 1)
if not exist build\dinput8.dll (echo build\dinput8.dll missing: run build.bat first & exit /b 1)
if exist "%GAME%\dinput8.dll" if not exist "%GAME%\LPC.installed" (
  echo game\LP2 already has a dinput8.dll that is not ours. Not installing.
  exit /b 1
)
rem Ledger 2026-11-06: regenerate LPC.sym on every install (one names source: work\ghidra-sync\names_merge.py)
python tools\gen_symbols.py || exit /b 1
copy /y build\dinput8.dll "%GAME%\dinput8.dll" >nul 2>&1
if errorlevel 1 (
  rem the old DLL is still loaded (e.g. by a crash snapshot): a loaded DLL can be renamed, then replaced
  if exist "%GAME%\dinput8.dll.old" del /f /q "%GAME%\dinput8.dll.old" 2>nul
  ren "%GAME%\dinput8.dll" dinput8.dll.old || (echo dinput8.dll is locked and cannot be renamed & exit /b 1)
  copy /y build\dinput8.dll "%GAME%\dinput8.dll" >nul || exit /b 1
  echo note: previous dinput8.dll was in use, renamed to dinput8.dll.old
)
copy /y build\LPC.sym "%GAME%\LPC.sym" >nul || exit /b 1
rem Probe 2026-11-06: LPC.types for the door's field-path reads (only read with [Dev] Door=1)
python tools\gen_types.py build >nul && copy /y build\LPC.types "%GAME%\LPC.types" >nul
rem Large Address Aware flag on our copy of the exe (4 GB of address space instead of 2 GB); undone by uninstall.bat
if not exist "%GAME%\LPC.laa" (
  python tools\laa.py "%GAME%\LP2DX11.exe" on || exit /b 1
  echo LP2DX11.exe> "%GAME%\LPC.laa"
)
rem files we add, plus files the DLL creates at runtime (LPC.ini, LPC.log, crash\)
(
  echo dinput8.dll
  echo dinput8.dll.old
  echo LPC.sym
  echo LPC.types
  echo LPC.ini
  echo LPC.log
  echo rebuild-verify.csv
  echo crash\
) > "%GAME%\LPC.installed"
echo installed into %GAME%
