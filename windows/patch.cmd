@echo off
rem Double-click: patches the GOG version found in the registry.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0patch.ps1" %*
pause
