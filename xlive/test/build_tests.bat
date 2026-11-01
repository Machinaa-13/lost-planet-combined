@echo off
rem Builds the no-game test tools into build\: probe_dummy.exe (what the dummy returns) and loopback_test.exe
rem (two-process test of Backend=Local through our xlive.dll).
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul 2>&1 || exit /b 1
cd /d "%~dp0"
if not exist ..\build mkdir ..\build
cl /nologo /O1 /MT /EHsc /W3 /D_CRT_SECURE_NO_WARNINGS /D_WINSOCK_DEPRECATED_NO_WARNINGS probe_dummy.cpp /Fo:..\build\ /Fe:..\build\probe_dummy.exe /link ws2_32.lib || exit /b 1
cl /nologo /O1 /MT /EHsc /W3 /std:c++17 /D_CRT_SECURE_NO_WARNINGS /D_WINSOCK_DEPRECATED_NO_WARNINGS loopback_test.cpp /Fo:..\build\ /Fe:..\build\loopback_test.exe /link ws2_32.lib || exit /b 1
