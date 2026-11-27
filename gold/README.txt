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
- No widescreen or other patches: those exist for the GOG version and the
  Gold update 3.03, not (yet) for this executable.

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
  installed), otherwise Wine. Options: --wine, --debug (music log in
  game/bin/AN-oggmm.log), --winecfg; DVG_DESKTOP=1024x768 for a virtual
  desktop if the 800x600 mode switch misbehaves.
- Remove: sh install.sh --uninstall (savegames are copied first), or --purge.

Savegames are in the game folder (savegames\). Running install again updates
the game and keeps them.
