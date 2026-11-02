@echo off
rem Builds LostPlanetCombined.exe (the shell, 32-bit like the game) with VS 2022 Build Tools. No dependencies:
rem static runtime (/MT), only Windows' own DLLs. Output: work\shell\LostPlanetCombined.exe (objects in work\shell\obj).
setlocal
set VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat
if not exist "%VCVARS%" (echo VS 2022 Build Tools not found & exit /b 1)
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
if not exist obj mkdir obj
cl /nologo /O1 /MT /EHsc /std:c++17 /W3 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /Fo:obj\ /Fd:obj\vc.pdb LostPlanetCombined.cpp ^
   /link /SUBSYSTEM:WINDOWS /OUT:LostPlanetCombined.exe /OPT:REF /OPT:ICF /MANIFEST:EMBED ^
   kernel32.lib user32.lib gdi32.lib shell32.lib advapi32.lib
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
echo built %~dp0LostPlanetCombined.exe
