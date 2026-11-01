@echo off
rem Builds build\dinput8.dll (32-bit) with VS 2022 Build Tools. MinHook and Dear ImGui are compiled in from third_party.
setlocal
set VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat
if not exist "%VCVARS%" (echo VS 2022 Build Tools not found & exit /b 1)
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
set MH=third_party\minhook
set IG=third_party\imgui
set SRC=src\*.cpp src\rebuild\*.cpp src\game\*.cpp src\feel\*.cpp src\dev\*.cpp src\ui\*.cpp %MH%\src\buffer.c %MH%\src\hook.c %MH%\src\trampoline.c %MH%\src\hde\hde32.c ^
    %IG%\imgui.cpp %IG%\imgui_draw.cpp %IG%\imgui_tables.cpp %IG%\imgui_widgets.cpp %IG%\imgui_impl_dx11.cpp
rem /EHa: a crash inside a shadow-verified rebuilt function is caught (catch(...)) instead of killing the game
cl /nologo /O2 /MT /Zi /EHa /std:c++17 /W3 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /I src /I %MH%\include /I %IG% ^
   /Fo:build\ /Fd:build\vc.pdb %SRC% ^
   /link /DLL /DEF:src\dinput8.def /OUT:build\dinput8.dll /PDB:build\dinput8.pdb /DEBUG /OPT:REF /OPT:ICF ^
   user32.lib kernel32.lib dbghelp.lib dxgi.lib d3d11.lib d3dcompiler.lib dxguid.lib ole32.lib windowscodecs.lib advapi32.lib
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
echo built build\dinput8.dll
