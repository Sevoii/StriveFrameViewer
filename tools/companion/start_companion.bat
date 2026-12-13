@echo off
rem Situation Library companion app: opens http://127.0.0.1:8765 in your browser. Close this window to stop it.
cd /d "%~dp0"
python server.py %*
if errorlevel 1 pause
