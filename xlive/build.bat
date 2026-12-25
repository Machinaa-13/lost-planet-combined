@echo off
rem Builds build\xlive.dll (32-bit) with VS 2022 Build Tools.
rem   build.bat         full build: Dummy + Local backends (+ Steam when the Steamworks SDK is found)
rem Game folder and SDK: tools\xlive_paths.py (LPC_GAME_DIR / LPC_STEAM_SDK, else searched upwards from here).
rem   build.bat step1   Dummy backend only (proxy + call log), emulation stubbed out
setlocal
set VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat
if not exist "%VCVARS%" (echo VS 2022 Build Tools not found & exit /b 1)
call "%VCVARS%" >nul 2>&1 || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
set PY=python
where python >nul 2>&1 || set PY=%LOCALAPPDATA%\Programs\Python\Python312\python.exe
"%PY%" tools\gen_def.py || exit /b 1
set DEFS=/DNDEBUG /D_CRT_SECURE_NO_WARNINGS /D_WINSOCK_DEPRECATED_NO_WARNINGS
set INC=/I src
set LIBS=kernel32.lib user32.lib ws2_32.lib advapi32.lib
if /i "%1"=="step1" goto step1
set SRC=src\main.cpp src\log.cpp src\wrappers.cpp src\builtin.cpp src\emu_net.cpp src\emu_session.cpp src\platform_local.cpp src\platform_steam.cpp
rem SDK as unpacked from Valve's zip (work\third_party\steamworks_sdk\sdk\...); gitignored, never committed
set SDK=
for /f "usebackq delims=" %%s in (`%PY% tools\xlive_paths.py sdk`) do set "SDK=%%s"
if defined SDK goto steam
if defined LPC_STEAM_SDK (echo LPC_STEAM_SDK is wrong & exit /b 1)
echo *** Steam backend: STUB ONLY, Steamworks SDK not found: this xlive.dll can't do Backend=Steam ***
if exist build\steam_api.dll del /f /q build\steam_api.dll
goto compile
:steam
echo Steam backend: real (%SDK%)
set DEFS=%DEFS% /DLPC_HAVE_STEAM
set INC=%INC% /I "%SDK%\public"
rem delay-loaded: Backend=Dummy/Local must start without steam_api.dll
set LIBS=%LIBS% "%SDK%\redistributable_bin\steam_api.lib" delayimp.lib /DELAYLOAD:steam_api.dll
copy /y "%SDK%\redistributable_bin\steam_api.dll" build\steam_api.dll >nul
goto compile
:step1
set SRC=src\main.cpp src\log.cpp src\wrappers.cpp src\builtin.cpp src\emu_stub.cpp
set DEFS=%DEFS% /DLPC_STEP1
:compile
cl /nologo /O2 /MT /Zi /EHsc /std:c++17 /W3 %DEFS% %INC% /Fo:build\ /Fd:build\vc.pdb %SRC% ^
   /link /DLL /DEF:src\xlive.def /OUT:build\xlive.dll /PDB:build\xlive.pdb /DEBUG /OPT:REF /OPT:ICF /SAFESEH:NO /MAP:build\xlive.map %LIBS%
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
"%PY%" tools\verify_exports.py || (echo EXPORT CHECK FAILED & exit /b 1)
echo built build\xlive.dll
