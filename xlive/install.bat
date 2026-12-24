@echo off
rem Installs our xlive.dll into game\LP2 (or the folder given as %1).
rem  - renames the community dummy xlive.dll to xlive_dummy.dll, only if that wasn't done already
rem  - copies build\xlive.dll in its place
rem  - records what it did in LPCNet.installed so uninstall.bat can undo exactly that
rem Never touches D:\Steam.
setlocal EnableDelayedExpansion
cd /d "%~dp0"
set GAME=%~dp0..\..\game\LP2
if not "%~1"=="" set GAME=%~1
for %%i in ("%GAME%") do set GAME=%%~fi
echo %GAME% | findstr /i /c:"\Steam\" >nul && (echo refusing to install under a Steam folder: %GAME% & exit /b 1)
if not exist "%GAME%\LP2DX11.exe" (echo %GAME%\LP2DX11.exe not found & exit /b 1)
if not exist build\xlive.dll (echo build\xlive.dll missing: run build.bat first & exit /b 1)
powershell -NoProfile -Command "if (Get-Process LP2DX11 -EA 0 | ? { $_.Path -like '%GAME%\*' }) { exit 1 }" || (echo LP2 is running from %GAME%. Quit it first. & exit /b 1)

set RENAMED=0
if exist "%GAME%\LPCNet.installed" findstr /x "renamed" "%GAME%\LPCNet.installed" >nul && set RENAMED=1

if exist "%GAME%\xlive_dummy.dll" (
  rem already renamed (by us earlier, or by hand). xlive.dll must be ours or missing.
  if exist "%GAME%\xlive.dll" (
    findstr /m /c:"LPC xlive.dll" "%GAME%\xlive.dll" >nul || (
      echo both xlive.dll and xlive_dummy.dll exist and xlive.dll is not ours. Not touching anything.
      exit /b 1
    )
  )
) else (
  if not exist "%GAME%\xlive.dll" (echo %GAME%\xlive.dll not found: nothing to wrap & exit /b 1)
  findstr /m /c:"LPC xlive.dll" "%GAME%\xlive.dll" >nul && (
    echo xlive.dll is already ours but xlive_dummy.dll is missing. Restore the dummy first.
    exit /b 1
  )
  ren "%GAME%\xlive.dll" xlive_dummy.dll || (echo could not rename xlive.dll & exit /b 1)
  set RENAMED=1
  echo renamed xlive.dll to xlive_dummy.dll
)
rem new file + move (Turbo3 2026-12-24): the old name may be a hard link into another copy or game\LP2; copy /y onto it
rem would write into that one too
copy /y build\xlive.dll "%GAME%\xlive.dll.new" >nul && move /y "%GAME%\xlive.dll.new" "%GAME%\xlive.dll" >nul 2>&1
if errorlevel 1 (
  if exist "%GAME%\xlive.dll.new" del /f /q "%GAME%\xlive.dll.new" 2>nul
  rem still mapped by a process (e.g. a WER crash snapshot): a loaded DLL can be renamed, then replaced
  if exist "%GAME%\xlive.dll.old" del /f /q "%GAME%\xlive.dll.old" 2>nul
  ren "%GAME%\xlive.dll" xlive.dll.old || (echo xlive.dll is locked and cannot be renamed & exit /b 1)
  copy /y build\xlive.dll "%GAME%\xlive.dll" >nul || (echo copy failed & exit /b 1)
  echo note: previous xlive.dll was in use, renamed to xlive.dll.old
)
rem steam_api.dll only from the Steamworks SDK we downloaded (never from another game), and never over one that isn't ours
set STEAMDLL=0
if exist build\steam_api.dll (
  set OURS=0
  if not exist "%GAME%\steam_api.dll" set OURS=1
  if exist "%GAME%\LPCNet.installed" findstr /x "steam_api.dll" "%GAME%\LPCNet.installed" >nul && set OURS=1
  if "!OURS!"=="1" (
    copy /y build\steam_api.dll "%GAME%\steam_api.dll.new" >nul && move /y "%GAME%\steam_api.dll.new" "%GAME%\steam_api.dll" >nul && set STEAMDLL=1
  ) else (
    echo note: %GAME% has a steam_api.dll that is not ours; left alone
  )
)
(
  echo # written by work\xlive\install.bat. Lines: renamed = we renamed the dummy; the rest are files we add or create.
  if "!RENAMED!"=="1" echo renamed
  echo xlive.dll
  echo xlive.dll.old
  if "!STEAMDLL!"=="1" echo steam_api.dll
  echo LPCNet.ini
  echo xlive.log
  echo xlive.1.log
  echo xlive.2.log
  echo xlive.3.log
) > "%GAME%\LPCNet.installed"
echo installed build\xlive.dll into %GAME%
