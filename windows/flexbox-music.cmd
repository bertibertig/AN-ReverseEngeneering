@echo off
rem Gold Edition without CD (Flexbox release): music from the Gold CD image.
rem
rem 1. Install "Die Voelker Gold Edition" from the Flexbox CD (JoWooD, 2003)
rem    as usual. Its dvge.exe has no copy protection and needs no CD.
rem 2. Drag the .cue (or CloneCD .ccd) of the Gold Edition CD image onto this
rem    file, or: flexbox-music.cmd D:\Images\CD01.cue ["C:\Games\DVGE"]
rem
rem Copies the audio tracks to bin\music\TrackNN.wav (anrip.exe) and
rem dll\winmm.dll next to dvge.exe, which then plays them instead of the CD.
rem dvge.exe is not changed. Windows XP and later. The game folder comes from
rem %WINDIR%\DieVoelkerGold.ini when it is left out.
setlocal
if "%~1"=="" goto usage
set "SHEET=%~f1"
set "GAME=%~2"
if not "%GAME%"=="" goto have_game
for %%I in ("%WINDIR%\DieV?lkerGold.ini") do (
  for /f "usebackq tokens=1,* delims==" %%A in ("%%~fI") do (
    if /i "%%A"=="HDDSearchPath" set "GAME=%%B"
  )
)
:have_game
if "%GAME%"=="" (
  echo No installed Gold Edition found. Install it from the Flexbox CD first,
  echo or pass the game folder: flexbox-music.cmd CD01.cue "C:\Games\DVGE"
  goto done
)
if "%GAME:~-1%"=="\" set "GAME=%GAME:~0,-1%"
set "EXE=%GAME%\bin\dvge.exe"
if not exist "%EXE%" (
  echo No bin\dvge.exe in "%GAME%".
  goto done
)
rem The Flexbox dvge.exe (March 2001) is 798720 bytes; the CD and 3.03
rem executables are patched with rip-music.cmd instead.
for %%F in ("%EXE%") do set "SIZE=%%~zF"
if not "%SIZE%"=="798720" (
  echo "%EXE%" is not the dvge.exe of the Flexbox release.
  echo For the Gold CD with update 3.03 use rip-music.cmd instead.
  goto done
)
if not exist "%~dp0anrip.exe" (
  echo anrip.exe is missing next to this file.
  goto done
)
if not exist "%~dp0dll\winmm.dll" (
  echo dll\winmm.dll is missing next to this file.
  goto done
)
echo Copying the music from "%SHEET%" ...
"%~dp0anrip.exe" "%SHEET%" "%GAME%\bin\music"
if errorlevel 1 (
  echo Copying the music failed.
  goto done
)
copy /y "%~dp0dll\winmm.dll" "%GAME%\bin\winmm.dll" >nul
if errorlevel 1 (
  echo Cannot write "%GAME%\bin\winmm.dll". Run this as administrator.
  goto done
)
echo Done. Start the game as usual; the music now comes from bin\music.
echo To undo: delete bin\winmm.dll (and bin\music).
goto done
:usage
echo Usage: flexbox-music.cmd GOLD-CD.cue ["C:\path\to\the\game"]
echo Or drag the .cue (or CloneCD .ccd) file of the Gold CD image onto flexbox-music.cmd.
:done
pause
