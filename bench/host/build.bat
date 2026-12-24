@echo off
rem bench: builds the test process and / or a DLL with our rebuilt functions (32-bit, VS 2022 Build Tools).
rem   build.bat host <outdir>
rem   build.bat ours <outdir> <source.cpp> [more...]      sources default to dll\src\game\*.cpp
setlocal EnableDelayedExpansion
set VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat
if not exist "%VCVARS%" (echo VS 2022 Build Tools not found & exit /b 1)
if "%VSCMD_ARG_TGT_ARCH%"=="" call "%VCVARS%" >nul || exit /b 1
set H=%~dp0
set SRC=%H%..\..\dll\src
set HDE=%H%..\..\dll\third_party\minhook\src\hde\hde32.c
set WHAT=%~1
set OUT=%~2
if not exist "%OUT%" mkdir "%OUT%"
if /i "%WHAT%"=="host" (
  cl /nologo /O2 /MT /Zi /EHa /std:c++17 /W3 /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX_OFF /Fo:"%OUT%"\ /Fd:"%OUT%\host.pdb" "%H%main.cpp" "%H%machine.cpp" "%HDE%" ^
    /link /INCREMENTAL:NO /OUT:"%OUT%\bench_host.exe" /BASE:0x6B000000 /FIXED /DYNAMICBASE:NO /NXCOMPAT /SAFESEH:NO /DEBUG
  exit /b !errorlevel!
)
shift
shift
set FILES=
:next
if "%~1"=="" goto go
set FILES=!FILES! "%~1"
shift
goto next
:go
if "!FILES!"=="" for %%f in ("%SRC%\game\*.cpp") do set FILES=!FILES! "%%f"
rem same code generation as dll\build.bat; /FI puts bench_reg.h in front of every source, /I game finds types.h for copies
cl /nologo /O2 /MT /Zi /EHa /std:c++17 /W3 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /I "%SRC%" /I "%SRC%\game" /I "%SRC%\rebuild" /I "%H%.." /FI "%H%bench_reg.h" /Fo:"%OUT%"\ /Fd:"%OUT%\ours.pdb" "%H%bench_reg.cpp" !FILES! "%H%bench_end.cpp" ^
   /link /DLL /OUT:"%OUT%\ours.dll" /PDB:"%OUT%\ours_link.pdb" /BASE:0x6D000000 /DYNAMICBASE:NO /DEBUG /OPT:REF /OPT:NOICF /INCREMENTAL:NO user32.lib kernel32.lib
exit /b %errorlevel%
