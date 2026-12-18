@echo off
rem Situation Library companion app: opens http://127.0.0.1:8765 in your browser. Close this window to stop it.
cd /d "%~dp0"
set PY=
where py >nul 2>nul && set PY=py -3
if not defined PY where python >nul 2>nul && set PY=python
if not defined PY (
  echo Python 3.9 or newer is needed to run the companion app.
  echo Get it from https://www.python.org/downloads/ and tick "Add python.exe to PATH" when installing.
  pause
  exit /b 1
)
%PY% server.py %*
if errorlevel 1 pause
