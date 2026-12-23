@echo off
if not "%~1"=="" (echo gamecopy\fgwatch\build.bat takes no arguments: it builds the program. Nothing done.& exit /b 2)
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /O2 /MT /W3 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE fgwatch.cpp /Fo:build\ /Fe:build\fgwatch.exe /link /SUBSYSTEM:WINDOWS user32.lib kernel32.lib shell32.lib || exit /b 1
echo built build\fgwatch.exe
