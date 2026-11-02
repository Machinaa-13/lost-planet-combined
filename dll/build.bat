@echo off
rem Builds build\dinput8.dll (32-bit) with VS 2022 Build Tools. MinHook and Dear ImGui are compiled in from third_party.
rem Optional first argument: an output folder (absolute, or relative to work\dll), so several agents can build at once
rem without overwriting each other, e.g. build.bat ..\scratch\keel\build
setlocal
set VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat
if not exist "%VCVARS%" (echo VS 2022 Build Tools not found & exit /b 1)
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
set OUT=build
if not "%~1"=="" set OUT=%~1
if not exist "%OUT%" mkdir "%OUT%"
set MH=third_party\minhook
set IG=third_party\imgui
rem src\shell\*.cpp: Hearth (job 08 B), file-use log for the shell
set SRC=src\*.cpp src\rebuild\*.cpp src\game\*.cpp src\feel\*.cpp src\dev\*.cpp src\ui\*.cpp src\shell\*.cpp src\door\*.cpp %MH%\src\buffer.c %MH%\src\hook.c %MH%\src\trampoline.c %MH%\src\hde\hde32.c ^
    %IG%\imgui.cpp %IG%\imgui_draw.cpp %IG%\imgui_tables.cpp %IG%\imgui_widgets.cpp %IG%\imgui_impl_dx11.cpp
rem /EHa: a crash inside a shadow-verified rebuilt function is caught (catch(...)) instead of killing the game
cl /nologo /O2 /MT /Zi /EHa /std:c++17 /W3 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /I src /I %MH%\include /I %IG% ^
   /Fo:"%OUT%"\ /Fd:"%OUT%\vc.pdb" %SRC% ^
   /link /DLL /DEF:src\dinput8.def /OUT:"%OUT%\dinput8.dll" /PDB:"%OUT%\dinput8.pdb" /DEBUG /OPT:REF /OPT:ICF ^
   user32.lib kernel32.lib dbghelp.lib dxgi.lib d3d11.lib d3dcompiler.lib dxguid.lib ole32.lib windowscodecs.lib advapi32.lib
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
if not exist "%OUT%\LPC.sym" if exist build\LPC.sym copy /y build\LPC.sym "%OUT%\LPC.sym" >nul
echo built %OUT%\dinput8.dll
