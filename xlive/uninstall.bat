@echo off
rem Undoes install.bat in game\LP2 (or the folder given as %1): removes our xlive.dll and the files it creates, and
rem renames xlive_dummy.dll back to xlive.dll. Never touches D:\Steam.
setlocal
set GAME=%~dp0..\..\game\LP2
if not "%~1"=="" set GAME=%~1
for %%i in ("%GAME%") do set GAME=%%~fi
if not exist "%GAME%\LPCNet.installed" (echo not installed in %GAME% & exit /b 0)
powershell -NoProfile -Command "if (Get-Process LP2DX11 -EA 0 | ? { $_.Path -like '%GAME%\*' }) { exit 1 }" || (echo LP2 is running from %GAME%. Quit it first. & exit /b 1)
if exist "%GAME%\xlive.dll" (
  findstr /m /c:"LPC xlive.dll" "%GAME%\xlive.dll" >nul || (echo xlive.dll is not ours. Not touching anything. & exit /b 1)
)
if not exist "%GAME%\xlive_dummy.dll" (echo xlive_dummy.dll is missing: cannot restore the dummy. Not touching anything. & exit /b 1)
for /f "usebackq eol=# delims=" %%f in ("%GAME%\LPCNet.installed") do (
  if not "%%~f"=="renamed" if exist "%GAME%\%%~f" del /f /q "%GAME%\%%~f"
)
rem the dummy goes back to xlive.dll whether we or someone else renamed it: the game needs an xlive.dll
ren "%GAME%\xlive_dummy.dll" xlive.dll || (echo could not rename xlive_dummy.dll back & exit /b 1)
del /f /q "%GAME%\LPCNet.installed"
echo uninstalled from %GAME% (dummy restored as xlive.dll)
