Die Voelker - Gold Edition (no CD needed)
=========================================

Private install package built from your own discs with
tools/make_gold_package.sh. It contains the game files: keep it for yourself.

What it is
- The Flexbox release of the Gold Edition (dvge.exe of March 2001, game
  version v3.0, with the add-on campaigns). That release has no copy
  protection, so no CD is needed. dvge.exe is unchanged.
- The music of the Gold CD as OGG files (bin\music\Track02-11.ogg).
  winmm.dll next to dvge.exe plays them when the game asks for CD audio, so
  the music comes from the hard disk, loops and follows the in-game music
  volume. The intro and outro videos are on the hard disk as well.
- dvge-patched.exe, which the shortcuts and the launcher start: the
  enhancements of this project for the Flexbox executable - resolutions up
  to 3840x2160 with the larger view, UI scale and closer map zoom (Ctrl +
  mouse wheel / mouse wheel), LAN multiplayer over TCP instead of DirectPlay,
  and the music from bin\music. dvge-patched-debug.exe writes logs for bug
  reports. The unchanged dvge.exe stays and still works (music through
  winmm.dll).

Windows (7 to 11)
- Double-click install.cmd and allow administrator rights (the game reads
  C:\Windows\DieVoelkerGold.ini with o-umlaut, like the original installer).
- Default folder C:\Spiele\Die Voelker Gold; another one:
    install.cmd -Target "D:\Games\Die Voelker Gold"
- Start: desktop shortcut "Die Voelker Gold".
- Remove: install.cmd -Uninstall (savegames are copied to Documents first).

Linux (Proton or Wine)
- sh install.sh
- Start: die-voelker-gold, or "Die Voelker Gold Edition" in the menu.
  Uses the newest GE-Proton (else Valve's Proton, through umu-run if
  installed), otherwise Wine. Options: --wine, --debug (diagnostic build,
  logs in game/bin/AN-*.log), --original (unchanged dvge.exe), --winecfg;
  DVG_DESKTOP=1024x768 for a virtual desktop if the 800x600 mode switch
  misbehaves.
- Remove: sh install.sh --uninstall (savegames are copied first), or --purge.

Savegames are in the game folder (savegames\). Running install again updates
the game and keeps them.
