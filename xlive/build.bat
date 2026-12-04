@echo off
rem Builds build\xlive.dll (32-bit) with VS 2022 Build Tools.
rem   build.bat         full build: Dummy + Local backends (+ Steam when work\third_party\steamworks_sdk exists)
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
if /i "%1"=="step1" (
  set SRC=src\main.cpp src\log.cpp src\wrappers.cpp src\builtin.cpp src\emu_stub.cpp
  set DEFS=%DEFS% /DLPC_STEP1
) else (
  set SRC=src\main.cpp src\log.cpp src\wrappers.cpp src\builtin.cpp src\emu_net.cpp src\emu_session.cpp src\platform_local.cpp src\platform_steam.cpp
  rem SDK as unpacked from Valve's zip (work\third_party\steamworks_sdk\sdk\...); gitignored, never committed
  if exist "..\third_party\steamworks_sdk\sdk\public\steam\steam_api_flat.h" (
    set DEFS=%DEFS% /DLPC_HAVE_STEAM
    set INC=%INC% /I ..\third_party\steamworks_sdk\sdk\public
    rem delay-loaded: Backend=Dummy/Local must start without steam_api.dll
    set LIBS=%LIBS% ..\third_party\steamworks_sdk\sdk\redistributable_bin\steam_api.lib delayimp.lib /DELAYLOAD:steam_api.dll
    echo Steamworks SDK found: building the Steam backend
    copy /y ..\third_party\steamworks_sdk\sdk\redistributable_bin\steam_api.dll build\steam_api.dll >nul
  ) else (
    echo Steamworks SDK not in work\third_party\steamworks_sdk: Steam backend stubbed
    if exist build\steam_api.dll del /f /q build\steam_api.dll
  )
)
cl /nologo /O2 /MT /Zi /EHsc /std:c++17 /W3 %DEFS% %INC% /Fo:build\ /Fd:build\vc.pdb %SRC% ^
   /link /DLL /DEF:src\xlive.def /OUT:build\xlive.dll /PDB:build\xlive.pdb /DEBUG /OPT:REF /OPT:ICF /SAFESEH:NO /MAP:build\xlive.map %LIBS%
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
"%PY%" tools\verify_exports.py || (echo EXPORT CHECK FAILED & exit /b 1)
echo built build\xlive.dll
