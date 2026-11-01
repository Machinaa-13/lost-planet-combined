@echo off
rem Removes everything listed in game\LP2\LPC.installed (our DLL, symbols, ini, log, crash folder) and the list itself.
setlocal
set GAME=%~dp0..\..\game\LP2
if not exist "%GAME%\LPC.installed" (echo not installed & exit /b 0)
if exist "%GAME%\LPC.laa" (
  python "%~dp0tools\laa.py" "%GAME%\LP2DX11.exe" off
  del /f /q "%GAME%\LPC.laa"
)
for /f "usebackq delims=" %%f in ("%GAME%\LPC.installed") do (
  if "%%~f"=="crash\" (
    if exist "%GAME%\crash" rmdir /s /q "%GAME%\crash"
  ) else (
    if exist "%GAME%\%%~f" del /f /q "%GAME%\%%~f"
  )
)
del /f /q "%GAME%\LPC.installed"
echo uninstalled from %GAME%
