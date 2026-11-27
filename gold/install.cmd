@echo off
rem Installs Die Voelker - Gold Edition (see install.ps1). Options: -Target "C:\..." -Uninstall
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
