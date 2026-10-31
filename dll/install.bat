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
if not exist build\LPC.sym (python tools\gen_symbols.py || exit /b 1)
copy /y build\dinput8.dll "%GAME%\dinput8.dll" >nul || exit /b 1
copy /y build\LPC.sym "%GAME%\LPC.sym" >nul || exit /b 1
rem files we add, plus files the DLL creates at runtime (LPC.ini, LPC.log, crash\)
(
  echo dinput8.dll
  echo LPC.sym
  echo LPC.ini
  echo LPC.log
  echo crash\
) > "%GAME%\LPC.installed"
echo installed into %GAME%
