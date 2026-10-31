@echo off
rem Drag LP2 ObjSet files (.711BD05E / .osf) or their .json onto this. Needs Python 3.
rem   OSF  -> <file>.json next to it
rem   JSON -> <file>.rebuilt next to it (the original is never overwritten)
rem Drag a FOLDER onto this to run the self-test (rebuilds every OSF in it and checks byte-for-byte).
setlocal
set "PY=python"
where py >nul 2>nul && set "PY=py -3"
if exist "%LOCALAPPDATA%\Programs\Python\Python312\python.exe" set "PY="%LOCALAPPDATA%\Programs\Python\Python312\python.exe""
if "%~1"=="" (echo Drag OSF / JSON files or a folder onto this file. & pause & exit /b)
if exist "%~1\" (
  %PY% "%~dp0osf.py" selftest %*
) else (
  %PY% "%~dp0osf.py" %*
)
echo.
pause
