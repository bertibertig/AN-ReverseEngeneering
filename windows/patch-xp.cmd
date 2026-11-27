@echo off
rem Windows XP and later: patches the GOG version found in the registry, or
rem the folder given with /gamedir:"C:\...". Needs no PowerShell or Python.
rem Options: see the top of patch-xp.js.
cscript //nologo "%~dp0patch-xp.js" %*
pause
