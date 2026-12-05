@echo off
rem Lost Planet Combined - tester setup. Double-click, or: Setup.bat [-Target D:\Games\LPC] [-LP2 <folder>] [-LP1 <folder>] [-Yes]
title Lost Planet Combined setup
powershell -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0setup\Setup.ps1" %*
echo.
pause
