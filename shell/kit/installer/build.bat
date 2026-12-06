@echo off
rem Builds Setup.exe (the kit's installer window) with the C# compiler that ships with Windows (.NET Framework 4.8):
rem nothing to download or install. Output: shell\kit\installer\Setup.exe (make_kit.py copies it to the kit root).
setlocal
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
if not exist "%CSC%" set CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe
if not exist "%CSC%" (echo .NET Framework 4 csc.exe not found & exit /b 1)
cd /d "%~dp0"
if not exist obj mkdir obj
set REFS=/r:System.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll /r:System.Web.Extensions.dll
set OPTS=/nologo /target:winexe /optimize+ /warn:4 /win32manifest:app.manifest %REFS%
rem pass 1 makes our icon (drawn in code), pass 2 builds the exe with it
"%CSC%" %OPTS% /out:obj\Setup-icon.exe Setup.cs || (echo BUILD FAILED & exit /b 1)
obj\Setup-icon.exe --make-ico obj\Setup.ico || (echo ICON FAILED & exit /b 1)
"%CSC%" %OPTS% /win32icon:obj\Setup.ico /out:Setup.exe Setup.cs || (echo BUILD FAILED & exit /b 1)
echo built %~dp0Setup.exe
