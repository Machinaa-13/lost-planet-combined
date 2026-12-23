@echo off
if not "%~1"=="" (echo tools\audiorec\build.bat takes no arguments: it builds the program. Nothing done.& exit /b 2)
rem Rig 2026-11-24: builds tools\audiorec\bin\audiorec.exe (ours, GUI subsystem: no console window) and Microsoft's
rem unchanged ApplicationLoopback sample (tools\audiorec\sample, needs WIL in tools\audiorec\wil-*) as
rem tools\audiorec\bin\ApplicationLoopback.exe (reference only; it is a console program, never run it in front of Chris).
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set ROOT=%~dp0..\..\..
set OUT=%ROOT%\tools\audiorec\bin
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /O2 /MT /EHsc /W3 /DUNICODE /D_UNICODE "%~dp0audiorec.cpp" /Fo:"%OUT%\audiorec.obj" /Fe:"%OUT%\audiorec.exe" ^
   /link /SUBSYSTEM:WINDOWS ole32.lib mmdevapi.lib shell32.lib user32.lib || exit /b 1
set S=%ROOT%\tools\audiorec\sample
for /d %%w in ("%ROOT%\tools\audiorec\wil-*") do set WIL=%%w\include
if exist "%S%\ApplicationLoopback.cpp" if defined WIL (
  cl /nologo /O2 /MT /EHsc /std:c++17 /DUNICODE /D_UNICODE /I "%WIL%" "%S%\ApplicationLoopback.cpp" "%S%\LoopbackCapture.cpp" ^
     /Fo:"%OUT%\\" /Fe:"%OUT%\ApplicationLoopback.exe" /link mfplat.lib mmdevapi.lib ole32.lib mfuuid.lib || exit /b 1
)
echo built %OUT%
