@echo off
rem Gold Edition (update 3.03 or Flexbox release): copies the music from a CD image (CUE or CloneCD .ccd) to
rem Bin\music and makes the patched game play it; patches only when no
rem patched game with music is there yet. Windows XP and later.
rem
rem   Drag the .cue file onto this file, or:
rem   rip-music.cmd D:\Images\CD01.cue
rem   rip-music.cmd D:\Images\CD01.cue /gamedir:"C:\Spiele\Die Voelker Gold" /update:D:\DvGeUpd303.exe
rem
rem Further options are those of patch-xp.js (see its top).
setlocal
if [%1]==[] goto usage
set "SHEET=%~f1"
set ARGS=
:collect
shift
if [%1]==[] goto run
set ARGS=%ARGS% %1
goto collect
:run
cscript //nologo "%~dp0patch-xp.js" /edition:anygold /musiconly "/cue:%SHEET%" %ARGS%
goto done
:usage
echo Usage: rip-music.cmd IMAGE.cue [/gamedir:"C:\..."] [/update:DvGeUpd303.exe]
echo Or drag the .cue (or CloneCD .ccd) file of the Gold CD image onto rip-music.cmd.
:done
pause
