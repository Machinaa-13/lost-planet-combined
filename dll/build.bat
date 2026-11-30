@echo off
rem Builds build\dinput8.dll (32-bit) with VS 2022 Build Tools. MinHook and Dear ImGui are compiled in from third_party.
rem Optional first argument: an output folder (absolute, or relative to work\dll), so several agents can build at once
rem without overwriting each other, e.g. build.bat ..\scratch\keel\build
rem Optional second argument (Keel, job 08): split = the host dinput8.dll + the hot-swappable lpc_game.dll
rem (notes\door.md "Hot-swappable module"); module = only lpc_game.dll (then: door reload-module); bad = a deliberately
rem faulting lpc_game.dll for the rollback test. Without it: the single dinput8.dll, as before.
setlocal EnableDelayedExpansion
set VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat
if not exist "%VCVARS%" (echo VS 2022 Build Tools not found & exit /b 1)
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
set OUT=build
if not "%~1"=="" set OUT=%~1
if not exist "%OUT%" mkdir "%OUT%"
set MH=third_party\minhook
set IG=third_party\imgui
set MHSRC=%MH%\src\buffer.c %MH%\src\hook.c %MH%\src\trampoline.c %MH%\src\hde\hde32.c
set IGSRC=%IG%\imgui.cpp %IG%\imgui_draw.cpp %IG%\imgui_tables.cpp %IG%\imgui_widgets.cpp %IG%\imgui_impl_dx11.cpp
rem Report 2026-11-29: the commit this build is made from, for bug reports (src\dev\bugreport.cpp): short sha, "+dirty"
rem when dll\src has uncommitted changes, "unknown" outside git
set GITSHA=unknown
set GITDIRTY=
for /f %%s in ('git -C "%~dp0." rev-parse --short HEAD 2^>nul') do set GITSHA=%%s
for /f %%s in ('git -C "%~dp0." status --porcelain --untracked-files=no -- src 2^>nul') do set GITDIRTY=+dirty
set GITSHA=%GITSHA%%GITDIRTY%
rem /EHa: a crash inside a shadow-verified rebuilt function is caught (catch(...)) instead of killing the game
set CFLAGS=/nologo /O2 /MT /Zi /EHa /std:c++17 /W3 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DLPC_GIT_SHA=\"%GITSHA%\" /I src /I %MH%\include /I %IG%
set LIBS=user32.lib kernel32.lib dbghelp.lib dxgi.lib d3d11.lib d3dcompiler.lib dxguid.lib ole32.lib windowscodecs.lib advapi32.lib shell32.lib
if /i "%~2"=="split" goto split
if /i "%~2"=="module" goto module
if /i "%~2"=="bad" goto module

rem src\shell\*.cpp: Hearth (job 08 B), file-use log for the shell
rem src\lp1\*.cpp: Forge 2026-11-02, LP1 mission runtime (host side in the split build)
set SRC=src\*.cpp src\rebuild\*.cpp src\game\*.cpp src\feel\*.cpp src\dev\*.cpp src\ui\*.cpp src\shell\*.cpp src\door\*.cpp src\lp1\*.cpp %MHSRC% %IGSRC%
cl %CFLAGS% /Fo:"%OUT%"\ /Fd:"%OUT%\vc.pdb" %SRC% ^
   /link /DLL /DEF:src\dinput8.def /OUT:"%OUT%\dinput8.dll" /PDB:"%OUT%\dinput8.pdb" /DEBUG /OPT:REF /OPT:ICF %LIBS%
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
rem Ledger 2026-11-06: always refresh LPC.sym (it used to be copied once and then went stale)
rem lead 2026-11-06: generate it first (a fresh worktree has no build\LPC.sym, so builds there shipped a stale one)
python tools\gen_symbols.py >nul || echo WARNING: LPC.sym not generated (python tools\gen_symbols.py)
if exist build\LPC.sym if /i not "%OUT%"=="build" copy /y build\LPC.sym "%OUT%\LPC.sym" >nul 2>&1
rem Probe 2026-11-06: LPC.types (struct fields for the door's field-path reads), always regenerated
python tools\gen_types.py "%OUT%" >nul || echo WARNING: LPC.types not generated (python tools\gen_types.py)
echo built %OUT%\dinput8.dll
exit /b 0

rem ---------------------------------------------------------------- split build
rem Module = what agents iterate on live: rebuilt functions, feel hooks, dev fly/speed, party. Everything else is host.
rem A file moves between the two by moving it between MODSRC and the exclusions below (and adding its cross calls to
rem module\module_shim.cpp / module\host_forward.cpp; the linker names them).
:split
set HOSTSRC=
for %%f in (src\*.cpp) do if /i not "%%~nxf"=="dev.cpp" if /i not "%%~nxf"=="party.cpp" set "HOSTSRC=!HOSTSRC! %%f"
set HOSTSRC=%HOSTSRC% src\feel\feel.cpp src\dev\*.cpp src\ui\*.cpp src\shell\*.cpp src\door\*.cpp src\lp1\*.cpp src\module\modhost.cpp src\module\host_forward.cpp
rem    (src\lp1\*.cpp added by Forge 2026-11-02: LP1 mission runtime, host side)
if not exist "%OUT%\host" mkdir "%OUT%\host"
cl %CFLAGS% /DLPC_SPLIT_HOST /Fo:"%OUT%\host"\ /Fd:"%OUT%\host\vc.pdb" %HOSTSRC% %MHSRC% %IGSRC% ^
   /link /DLL /DEF:src\dinput8.def /OUT:"%OUT%\dinput8.dll" /PDB:"%OUT%\dinput8.pdb" /DEBUG /OPT:REF /OPT:ICF %LIBS%
if errorlevel 1 (echo HOST BUILD FAILED & exit /b 1)
rem Ledger 2026-11-06: always refresh LPC.sym (it used to be copied once and then went stale)
rem lead 2026-11-06: generate it first (a fresh worktree has no build\LPC.sym, so builds there shipped a stale one)
python tools\gen_symbols.py >nul || echo WARNING: LPC.sym not generated (python tools\gen_symbols.py)
if exist build\LPC.sym if /i not "%OUT%"=="build" copy /y build\LPC.sym "%OUT%\LPC.sym" >nul 2>&1
rem Probe 2026-11-06: LPC.types (struct fields for the door's field-path reads), always regenerated
python tools\gen_types.py "%OUT%" >nul || echo WARNING: LPC.types not generated (python tools\gen_types.py)
echo built %OUT%\dinput8.dll (host)

:module
rem Hang 2026-11-25: lp2_locks.cpp in the module too (feel\ and dev.cpp guard their LP2 calls with it)
set MODSRC=src\rebuild\*.cpp src\game\*.cpp src\feel\*.cpp src\dev.cpp src\party.cpp src\module\module_main.cpp src\module\module_shim.cpp src\lp2_locks.cpp
set MODDEF=/DLPC_MODULE
set MODNAME=lpc_game.dll
if /i "%~2"=="bad" (set MODDEF=/DLPC_MODULE /DLPC_BAD_MODULE& set MODNAME=lpc_game_bad.dll)
if not exist "%OUT%\mod" mkdir "%OUT%\mod"
rem a unique PDB name per build: the loaded copy keeps its PDB open, so the next build can't overwrite a shared one
for /f %%t in ('powershell -NoProfile -Command "Get-Date -Format HHmmss"') do set STAMP=%%t
cl %CFLAGS% %MODDEF% /Fo:"%OUT%\mod"\ /Fd:"%OUT%\mod\vc.pdb" %MODSRC% ^
   /link /DLL /OUT:"%OUT%\%MODNAME%" /PDB:"%OUT%\mod\lpc_game_%STAMP%.pdb" /DEBUG /OPT:REF /OPT:ICF %LIBS%
if errorlevel 1 (echo MODULE BUILD FAILED & exit /b 1)
echo built %OUT%\%MODNAME%
exit /b 0
