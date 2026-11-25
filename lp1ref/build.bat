@echo off
rem Lumen2 2026-11-03: builds the LP1 reference rig into an output folder (default build\): Steam.dll and steam_api.dll
rem stand-ins, and the dinput8.dll proxy lp1ref (camera / shots / input for reference shots). See notes\lp1-reference.md.
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
set OUT=build
if not "%~1"=="" set OUT=%~1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /O2 /MT /LD /DSTEAM2 steam_stub.cpp /Fo:"%OUT%\s2.obj" /Fe:"%OUT%\Steam.dll" || exit /b 1
cl /nologo /O2 /MT /LD /DSTEAMAPI steam_stub.cpp /Fo:"%OUT%\sa.obj" /Fe:"%OUT%\steam_api.dll" || exit /b 1
cl /nologo /O2 /MT lp1safe.cpp /Fo:"%OUT%\ls.obj" /Fe:"%OUT%\lp1safe.exe" /link user32.lib kernel32.lib || exit /b 1
if exist lp1ref.cpp (
  cl /nologo /O2 /MT /LD /EHsc /std:c++17 /D_CRT_SECURE_NO_WARNINGS /I ..\dll\third_party\minhook\include lp1ref.cpp lp1door.cpp lp1inst.cpp lp1rig.cpp ..\dll\third_party\minhook\src\buffer.c ..\dll\third_party\minhook\src\hook.c ..\dll\third_party\minhook\src\trampoline.c ..\dll\third_party\minhook\src\hde\hde32.c /Fo:"%OUT%"\ /Fe:"%OUT%\dinput8.dll" /link /DEF:lp1ref.def user32.lib kernel32.lib advapi32.lib shell32.lib ole32.lib || exit /b 1
)
rem Mirror 2026-11-06: lp1door.cpp = the LP1 door (\\.\pipe\lp1-door; client lp1door.py); lp1safe also refuses / stops LP1 while Chris's game\LP2 runs
echo built %OUT%
