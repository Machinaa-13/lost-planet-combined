@echo off
rem Builds mfgrab.exe (still frames from a video via Media Foundation) into work\scratch\mock.
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
if not exist ..\..\scratch\mock mkdir ..\..\scratch\mock
cl /nologo /O2 /EHsc /std:c++17 mfgrab.cpp /Fe:..\..\scratch\mock\mfgrab.exe /Fo:..\..\scratch\mock\ /link /SUBSYSTEM:CONSOLE
