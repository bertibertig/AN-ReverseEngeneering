# Playtest-Prüfliste

Was beim Anspielen der gepatchten `AN.exe` geprüft werden soll. Jede Änderung
an Patches oder Proxy-DLLs bekommt hier einen prüfbaren Punkt mit Commit-Hash.
Abhaken (`[x]`) erst nach einem Test im echten Spiel, mit Plattform und Datum.

Plattformen: **Win** = Windows 10/11, **XP** = Windows XP (SP2/SP3), **Wine** = Wine unter Linux,
**Proton** = Steam/Proton (Spiel als Nicht-Steam-Spiel).

## Vorbereitung

- Gepatchte EXE und die passenden DLLs (`oggmm.dll`, ggf. `antrace.dll`)
  nach `Alien Nations/Bin` kopieren; die Original-`AN.exe` bleibt unverändert.
- Unter Wine/Proton muss `%WINDIR%\AlienNations_usa.ini` mit
  `[SearchPaths] HDDSearchPath=` und `CDSearchPath=` (Spielordner mit `\` am
  Ende) existieren; sonst meldet das Spiel „Couldn't open initialization-file!“.

## Auflösung (`tools/patch_resolution.py`, Commit b3d7cc5)

- [ ] Optionsmenü: Auflösung schaltet 800×600 → 1024×768 → 1280×720 → 1680×1050 → 1920×1080 → 1920×1200 → 2560×1440 → 3840×2160 → 800×600 (Win / Wine / Proton)
- [ ] Beschriftung zeigt „1920x1080“ vollständig, auch beim Öffnen der Grafikeinstellungen (Commit e9b5d7e)
      — Proton (headless, 2026-11-25): ok

- [ ] 1280×720, 2560×1440, 3840×2160: Leiste lückenlos, Karte vollständig, flüssig (Commit 28e4b50)
      — Proton (headless, 2026-11-25): Bilder ok, Geschwindigkeit nicht messbar
- [ ] 4K mit UI-Größe und Zoom 250/300 % (Strg+Rad bzw. Rad): scharf, klickbar, flüssig (Commit 28e4b50)
      — Proton (headless, 2026-11-25): Bild ok

## Auflösung allgemein (Commit b3d7cc5; UI-Skalierung entfernt in bf1d378)

- [ ] Hauptmenü und Spielmenü bleiben 800×600; die gewählte Auflösung greift beim Zurückkehren ins Spiel
      — Proton (headless, 2026-11-25): ok
- [ ] Gespeicherte Auflösung aus `savegames\an.cfg` bleibt nach Neustart erhalten
      — Proton (headless, 2026-11-25): in der Partie auf 1920 umgestellt, beendet, Neustart in 1920 ok
- [ ] Hauptmenü wird nicht doppelt/verschoben gezeichnet (unter Xvfb mit 24 Bit erschien das Menü
      zweimal nebeneinander, das Intro nur oben links; vermutlich Xvfb/16-Bit-DirectDraw, auf echtem Bildschirm prüfen)
- [ ] Mehrspieler bei 1024×768 und 1920×1080: Layout unverzerrt (die entfernte UI-Skalierung griff nur dort)

## Absturz beim Spielstart behoben (`tools/patch_widescreen.py`, Commit 0174810)

- [ ] Einspielermodus → Einführung → Missionsliste erscheint, Mission startet ohne Absturz (Win / Wine / Proton)
      — Proton (headless, 2026-11-25): Mission „Einführung in die Steuerung“ läuft, kein `AN-crash.log`
- [ ] Endlosspiel und Kampagne starten, Spielstand laden: kein Absturz (vorher `c0000005` bei `0x00421C51`)

## PE-Fix Code-Caves (Commit fa41070)

- [ ] **Windows:** gepatchte EXE startet und das Umschalten der Auflösung stürzt nicht ab
      (vorher lagen die Code-Caves hinter `.text`-VirtualSize; Windows hätte dort Nullen geladen)

## OGG-Musik (`audio/oggmm.c`, Commits c42f4de, 3fcbbce)

- [ ] Hauptmenü spielt Track02 und wiederholt ihn nach dem Ende (Win / Wine / Proton)
      — Wine (headless, 2026-11-25): Spiel fordert Track 2→2 an, Decoder startet; Hören und Schleife noch offen
- [ ] Neues Spiel startet mit Track03, danach Track04 … Track11 nacheinander, dann wieder Track03
- [ ] Spielmenü während der Partie öffnen → Track02; Menü schließen → Spielmusik läuft an der alten Stelle weiter
- [ ] Spielstand laden → Musik setzt beim im Spielstand gespeicherten Track ein
- [ ] Musik-Lautstärkeregler im Spiel ändert nur die Musik (nicht Effekte, nicht die Systemlautstärke)
- [ ] Lautstärke 0 pausiert die Musik, Hochregeln setzt sie fort
- [ ] Musik-Option aus/an im Optionsmenü stoppt bzw. startet die Musik
- [ ] Alt-Tab aus dem Spiel pausiert die Musik, Zurückwechseln setzt sie an der gleichen Stelle fort
- [ ] Kein Knacken/Stottern, keine Lücke beim Trackwechsel
- [ ] Spiel beenden: kein Hänger, keine Musik läuft weiter
- [ ] Lautstärke bleibt nach Neustart erhalten (das Spiel speichert sie in `an.cfg`)

## Linux-Paket (`linux/install.sh`, `linux/alien-nations`, Commit 3891b09)

- [ ] `sh linux/install.sh --check` meldet fehlende Pakete verständlich (z. B. ohne Wine-Entwicklungspaket)
- [ ] Installation aus dem echten GOG-Ordner läuft ohne Fehler durch; der GOG-Ordner bleibt unverändert
- [ ] Startmenü-Eintrag „Alien Nations“ erscheint mit GOG-Icon und startet das Spiel
- [ ] Spiel startet ohne Wine-Mono/Gecko-Dialog, Intro läuft, Hauptmenü erscheint
- [ ] Menümusik (Track02) und Soundeffekte sind hörbar (PipeWire/PulseAudio)
- [ ] Partie starten: Spielmusik ab Track03, Effekte hörbar, Auflösung 1920×1080 umschaltbar
- [ ] Spielstand speichern, Spiel beenden, neu starten, Spielstand laden
- [ ] Nach dem Beenden ist die Desktop-Auflösung wieder normal (sonst `--desktop` testen)
- [ ] `alien-nations --desktop` läuft im Wine-Fenster (virtueller Desktop)
- [ ] `alien-nations --debug` legt Logs (`AN-oggmm-*.log`, ggf. `AN-crash-*.log`) in `~/.local/share/alien-nations/logs` ab
- [ ] Erneutes `install.sh` (Update) behält die Spielstände
- [ ] `install.sh --uninstall` entfernt Präfix, Starter, Menüeintrag und Icon und sichert die Spielstände
- [ ] Wayland-Session (XWayland) und X11-Session getestet

## 1920×1080 im Spiel (Moduswechsel-Fix, `tools/patch_resolution.py`, Commit d626f0a)

- [ ] Gespeichert 1920×1080: Partie starten ohne Absturz (vorher `c0000005` bei `0x00433ba5`) (Win / Wine / Proton)
      — Proton (headless, 2026-11-25): Tutorial-Mission läuft, mehr Spielwelt sichtbar, Seitenleiste rechts
- [ ] Maus trifft bei 1920×1080 Karte und Seitenleiste
      — Proton (headless, 2026-11-25): Klick auf Rathaus wählt es aus
- [ ] Seitenleiste bei 1920: Hintergrundgrafik in voller Höhe, keine störende Naht, bei Pimmons, Amazonen und Sajikis (Commits bf1d378, eaa76fe)
      — Proton (headless, 2026-11-25): alle drei Völker (Endlosspiel) und alle sechs Reiter ok
- [ ] Auflösung im Optionsmenü während der Partie umschalten, alle Wege, auch zwei Klicks (1024→1920→800) (Commit bf1d378)
      — Proton (headless, 2026-11-25): 1024→1920, 1920→800, 1920→800→1024, 1024→1920→800 ok
- [ ] Monitor ohne 1920×1080: Umschalten springt von 1024 auf 800 (Commit 7a8299c) (Win)
      — Proton (headless, 2026-11-25): mit absichtlich fehlendem Modus nachgestellt, ok
- [ ] **Windows:** 1920×1080 wird im Optionsmenü angeboten (16-Bit-Modus vorhanden) und die Partie startet
- [ ] Bei 1920 speichern und laden
      — Proton (headless, 2026-11-25): ok
- [ ] Meldungsfenster bei 1920 erscheinen oben links (wie bei 1024; bekannt), OK-Knopf klickbar
- [ ] 1024×768 unverändert wie im Original

## 16:10: 1680×1050 und 1920×1200 (Commit 0811d20)

- [ ] Beide Auflösungen im Optionsmenü wählbar, Beschriftung vollständig, auch beim Öffnen (Win / Wine / Proton)
      — Proton (headless, 2026-11-25): ganzer Kreislauf, Wechsel mitten in der Partie ok
- [ ] 1920×1080 ↔ 1920×1200 (gleiche Breite): Bild und Beschriftung stimmen
      — Proton (headless, 2026-11-25): ok
- [ ] Monitor ohne einen der Modi: er wird übersprungen
      — Proton (headless, 2026-11-25): auf 1680×1050-Schirm werden beide 1920er übersprungen, ok
- [ ] Seitenleiste in voller Höhe ohne störende Naht, alle drei Völker
      — Proton (headless, 2026-11-25): 1200 alle drei, 1050 Pimmons ok
- [ ] 1920×1200: speichern, laden, beenden, Neustart behält die Auflösung
      — Proton (headless, 2026-11-25): ok

## UI-Skalierung und Zoom (`view/anview.c`, Commit 549dd22)

Vorbereitung: `linux/install.sh` neu ausführen oder `--view`-EXE + `anvid.dll` nach `Bin`.

- [ ] Mausrad über der Karte zoomt auf den Mauszeiger über 100 % hinaus; zurück bis in den Zoom des Spiels (Win / Wine / Proton)
      — Proton (headless, 2026-11-25): 1920×1080 100–150 %, 1920×1200 200 %, 1680×1050 130 % ok
- [ ] Strg+Rad und Strg+Plus/Minus ändern die Größe der Seitenleiste, Strg+Bild auf/ab den Zoom
      — Proton (headless, 2026-11-25): ok
- [ ] Klicks treffen auf Karte, Minikarte und Seitenleiste bei jeder Stufe; Randscrollen an allen vier Seiten
      — Proton (headless, 2026-11-25): Klicks Karte/Leiste, Scrollen links/rechts/oben ok
- [ ] Nach Änderung der UI-Größe und Reiterwechsel: Listen und Scrollpfeile richtig (bekannt: die offene Liste behält bis dahin die alte Höhe)
- [ ] Einheiten mit Rahmen auswählen und Gebäude setzen bei Zoom > 100 %
- [ ] Meldungsfenster bei Zoom > 100 % lesbar und klickbar
- [ ] Zoom-Einstellungen überstehen Menü, Laden und Neustart (`savegames\an-view.ini`)
      — Proton (headless, 2026-11-25): Menü und Neustart ok
- [ ] Auflösung wechseln mit aktivem Zoom: Stufen werden passend begrenzt, 800×600 bleibt unskaliert
      — Proton (headless, 2026-11-25): 1920 → 800 → 1024 und Start in 800×600 ok
- [ ] Flüssig auf echtem Bildschirm, Bild scharf genug; **Windows:** `anvid.dll` lädt, Farben stimmen
- [ ] Mehrspieler mit Zoom/UI-Skalierung
- [ ] `--variant ogg` ohne `anvid.dll`: Seitenleiste wie vorher
      — Proton (headless, 2026-11-25): 1920×1080 und Musik ok

## Mehrspieler über TCP (`net/annet.c`, `--net`, Commit 7423872)

- [ ] Zwei Rechner im LAN: Verbindung „TCP/IP Verbindung“, Spiel erscheint ohne „Suchen“ in der Liste mit „(1/2)“ (Win↔Win, Win↔Proton, Proton↔Proton)
      — Proton (headless, 2026-11-25): 2 und 3 Instanzen auf einem Rechner ok; getrennte Netzwerk-Namespaces nur mit Testprogramm ok
- [ ] Windows-Firewall fragt beim ersten Start; nach Zulassen können andere beitreten
- [ ] Host in `savegames\an-net.ini` eingetragen (`Hosts=`): Spiel erscheint auch ohne Broadcast (VPN)
- [ ] Lobby: Volk gewählt, zurück, erneut beitreten; Spielerzahl in der Liste stimmt; Chat kommt bei allen an
      — Proton (headless, 2026-11-25): ok
- [ ] Partie zu dritt: Einheiten, Gebäude, Geld und Kämpfe auf allen Rechnern gleich; auch nach einer Stunde
      — Proton (headless, 2026-11-25): Start, Bewegen und Siedlung gründen (2 Spieler); Objekttabellen aller Prozesse gleich, keine lange Partie
- [ ] Spielgeschwindigkeit und Pause des Hosts wirken bei allen; Spiel läuft so flüssig wie allein
- [ ] Netzwerkkabel/WLAN kurz trennen (< 30 s): Partie läuft danach weiter und holt auf
      — Proton (headless, 2026-11-25): Socket gekappt und Client 16 s eingefroren ok
- [ ] Spieler beendet: andere sehen die Meldung und spielen weiter; Host beendet: „Der Server hat die Session beendet!“; danach neues Spiel ohne Neustart, auch mit anderem Host
      — Proton (headless, 2026-11-25): ok, auch nach Absturz (nach 30 s)
- [ ] Spieler geht während des Ladens verloren: die anderen starten trotzdem (vorher ewiges Warten)
      — Proton (headless, 2026-11-25): ok mit eingefrorenem Client
- [ ] Mehrspieler-Spielstand speichern und laden
- [ ] Einzelspieler mit `--net` unverändert
      — Proton (headless, 2026-11-25): Tutorial 90 s ok

## Sechs Spieler, gleiche Völker, 1024er-Karten (`net/players.c`, nur GOG; Commits 749f040, 632b912)

- [ ] Lobby mit 6 Spielern, jedes Volk zweimal; alle starten an getrennten Orten (Win / Proton)
      — Proton (headless, 2026-11-25): 6 Instanzen, 10 bzw. 11 Startplätze, Gelände überall gleich
- [ ] Zweites Volk gleicher Rasse: Gebäude, Baumenü, Erfindungen vollständig wie beim ersten
      — Proton (headless, 2026-11-25): ok
- [ ] Diplomatie/Handel zwischen gleichen Völkern; Namen erscheinen als „Spieler (Volk)“, Überschrift überdeckt keinen Knopf
      — Proton (headless, 2026-11-25): Diplomatie und Handelsroute ok; Beschriftung noch nicht angesehen
- [ ] Lange Partie zu sechst mit Kämpfen: keine Abweichung zwischen den Rechnern
- [ ] Weltgröße „1024“ im Menü (Einzel- und Mehrspieler), Text passt
      — Proton (headless, 2026-11-25): ok
- [ ] Einzelspiel auf 1024: Stadt gründen, speichern, laden; Minikarte und Scrollen über die ganze Karte
      — Proton (headless, 2026-11-25): gründen, speichern (10,7 MB), laden ok; Minikarte nicht geprüft
- [ ] 6 Spieler auf 1024: läuft flüssig auf echtem Bildschirm, auch nach einer Stunde
      — Proton (headless, 2026-11-25): Start ok, 16 865 Objekte auf allen gleich
- [ ] Einzelspieler-Spielstände von vorher laden (Format unverändert)

## Flexbox-Mehrspieler und sechs Spieler (Commit 2c7a230)

- [ ] **Flexbox/Gold 3.03:** Mehrspieler mit Weltparameter „Addon: ja“: Spielstart ohne Absturz beim Host (behoben: Geländeprüfung in `annet.dll` las das Kartenobjekt im GOG-Format)
- [ ] **Flexbox:** 2 Spieler: beide Seiten starten, gleiche Karte (AN-net.log: „terrain of link 0 is the same“)
- [ ] **Flexbox:** Seitenleiste im Mehrspieler: Rahmen des eigenen Volks (Amazonen: Bambus), kein weißer Bereich oben rechts
      — Proton (headless, 2026-11-27): Host Amazonen + Client Sajiki ok. Der Fehler kam vom Testaufbau: Instanzen teilten sich die Datei `interface.ic`, die das Spiel beim Start mit den Grafiken des eigenen Volks neu schreibt. Auf getrennten Rechnern tritt er nicht auf; zwei Instanzen auf einem PC brauchen je einen eigenen Spielordner.
- [ ] **Flexbox:** 6 Spieler (jedes Volk zweimal): Lobby, Start, Startpositionen (mit MAGICEYE prüfen), eigene Städte
      — Proton (headless, 2026-11-27): Addon nein/groß und Addon ja/groß: 6 getrennte Startplätze, Gelände überall gleich, kein DESYNC
- [ ] **Flexbox:** 6 Spieler mit „Addon: ja“ (eigene Startplatzsuche des Add-ons): 6 Startplätze weit auseinander, keine zwei Spieler am selben Ort (Commit 5ff9951)
      — Proton (headless, 2026-11-27): groß und riesig, Abstände ≥ 1/10 Kartenbreite, AN-net.log „start position N“
- [ ] **Flexbox:** Weltgröße „riesig“ (1024 × 1024) nach „groß“, mit und ohne Addon; 2 und 6 Spieler starten (Commit 5ff9951)
      — Proton (headless, 2026-11-27): Beschriftung „riesig“, 2 Spieler ok, 6 Spieler ok in 2 von 3 Läufen; einmal beendete sich der Host kurz nach dem Erzeugen der Karte ohne Absturzprotokoll (nicht wieder aufgetreten, Ursache offen)
- [ ] **Flexbox:** Minikarte im Mehrspieler unter Proton/Windows normal (unter Wine in Xvfb weiß, nur Testumgebung)

## Proton (`linux/install.sh`, `linux/alien-nations`, Commit 0f4e57f)

- [ ] `sh linux/install.sh --check` wählt Proton (neuestes GE-Proton) und meldet umu-run und DLL-Toolchain
- [ ] Installation mit Proton: Spiel startet über Startmenü-Eintrag, Intro, Hauptmenü, ohne Wine-Dialoge
      — Proton (headless, 2026-11-25, GE-Proton11-12 + umu): Intro mit Ton erreicht
- [ ] Menümusik ist Track02 und wiederholt sich; Partie spielt Track03 ff. (hörbar prüfen)
      — Proton (headless, 2026-11-25): per Kreuzkorrelation Menü = Track02 (0,95), Mission = Track03 (0,99)
- [ ] Soundeffekte im Spiel hörbar; Musik- und Effektlautstärke getrennt regelbar
- [ ] Vollbild auf echtem Bildschirm: 800×600 wird von Proton sauber skaliert, nach dem Beenden stimmt die Desktop-Auflösung
- [ ] 1920×1080 im Optionsmenü unter Proton; Maus trifft die Buttons
- [ ] Alt-Tab raus und rein: Bild kommt zurück, Musik setzt fort
- [ ] `alien-nations --desktop` unter Proton (virtueller Desktop) und wieder `--no-desktop`
- [ ] Nach einem GE-Proton-Update (alte Version gelöscht) startet der Launcher mit der neuesten
- [ ] Ohne umu-run (`proton run` direkt) startet das Spiel ebenfalls
- [ ] **Steam:** Nicht-Steam-Spiel mit Startoption `alien-nations --steam %command%` + Proton: erster Start ohne „Couldn't open initialization-file!“
      — simuliert (2026-11-25, leerer compatdata-Ordner): INI überlebt die Präfix-Erstellung, Hauptmenü erreicht
- [ ] **Steam Deck / Big Picture:** Steuerung per Touchpad/Maus-Emulation brauchbar
- [ ] `--steam --debug %command%` startet `AN-patched-debug.exe`; `AN-oggmm.log`/`AN-crash.log` liegen danach in `~/.local/share/alien-nations/game/Bin` (im Steam-Modus werden sie nicht in `logs/` kopiert)
- [ ] DLLs mit mingw-w64 gebaut (`AN_DLL_TOOLCHAIN=mingw`): Musik läuft unter Proton und **Windows**

## Absturzdiagnose (`debug/antrace.c`, Commit b3d7cc5)

- [ ] Debug-Variante startet normal; bei einem Absturz entsteht `AN-crash.log` neben der EXE

## Native-Port-Hooks (`native/anhook.c`, `tools/patch_native.py`, Commits f8bea40, 2fb05bf)

Vorbereitung: `sh tools/build_anhook.sh`, `python3 tools/patch_native.py --audio` (oder
`tools/patch_widescreen.py --native --audio`), EXE + `anhook.dll` + `oggmm.dll` nach `Bin`.

- [ ] `AN-native-ogg.exe` startet, Intro, Hauptmenü erscheint; `AN-hook.log` meldet „1 of 1 hooks installed“ (Win / Wine / Proton)
      — Wine (headless, 2026-11-25): Menü erreicht, 3 Aufrufe von 0x0048b520, 0 Abweichungen
- [ ] Mit `AN_HOOK_VERIFY=1`: Menüs öffnen, Auflösung umschalten, Partie starten — Log zeigt keine `MISMATCH`-Zeile
- [ ] Mit `AN_HOOK_ALL=1 AN_HOOK_VERIFY=1` eine Partie spielen (Karte scrollen, Siedler laufen lassen):
      `tile_address` wird aufgerufen (Log zeigt Rastergröße), keine `MISMATCH`-Zeile, kein Absturz
- [ ] `patch_widescreen.py --native --audio`: 1920×1080 + Hooks zusammen, Menü und Partie wie ohne Hooks
- [ ] **Windows:** `anhook.dll` lädt (Druckdialog-Weiterleitung `PrintDlgA` stört nicht), Hooks aktiv
- [ ] `AN_HOOK_DISABLE=1`: Log meldet „no hooks installed“, Spiel läuft normal

## Patch-Skripte und Gold Edition (Commit 5c29994)

- [ ] **Windows:** `windows\patch.cmd` findet die GOG-Version, `AN-patched.exe` startet; `-Uninstall` räumt auf
- [ ] **Windows (PowerShell 5.1):** `patch.ps1 -GameDir …` läuft ohne Fehlermeldung
- [ ] `sh linux/patch.sh SPIELORDNER`, dann `play-proton.sh`: Spiel startet mit Musik
      — Proton (headless, 2026-11-25): startet, Intro läuft
- [ ] Gold 3.03: `--update DvGeUpd303.exe --cue CD01.cue`; Menüs, Auflösungen, Musik aus WAV
      — Proton (headless, 2026-11-25): Menüs und Auflösungen ok; Partie startet nicht (CD-Prüfung von 3.03, siehe notes/gold.md)
- [ ] Gold 3.03 **mit passender Original-CD**: Partie, UI-Größe/Zoom, Mehrspieler
- [ ] GOG und Gold sehen gegenseitig keine Mehrspieler-Partien

## Release v1.0 (Tag v1.0, Pakete aus GitHub Actions)

- [ ] `alien-nations-patch-v1.0-windows.zip` herunterladen, entpacken, `patch.cmd` auf die GOG-Version: Spiel startet mit Musik, Mehrspieler-Liste findet andere
- [ ] `alien-nations-patch-v1.0-linux.tar.gz`: `sh patch.sh SPIELORDNER`, Start über Proton
- [ ] `VERSION` im Paket zeigt `v1.0`

## Windows XP (`windows/patch-xp.cmd`, Commit f148cb5)

- [ ] **XP:** `patch-xp.cmd` (Doppelklick) findet die GOG-Version über die Registry, schreibt `AN-patched.exe`, `AN-patched-debug.exe` und die vier DLLs
- [ ] **XP:** `patch-xp.cmd /gamedir:"C:\…"` mit Leerzeichen/Umlauten im Pfad; Prüfung dauert auf alter Hardware unter einer Minute
- [ ] **XP:** `AN-patched.exe` startet; die DLLs laden (keine Meldung über fehlende `api-ms-win-crt-*.dll`), Widescreen-Auflösungen, Zoom/UI-Größe, OGG-Musik
- [ ] **XP, CPU ohne SSE2** (Pentium III / Athlon XP): Spiel mit allen DLLs startet ohne „illegal instruction“
- [ ] **XP:** Mehrspieler über LAN gegen Windows 10/11 bzw. Proton; XP-Firewall fragt beim ersten Mal
- [ ] **XP, Gold 3.03:** `/update:DvGeUpd303.exe /cue:CD01.cue` erzeugt `dvge-patched.exe` und `Bin\music\TrackNN.wav`; mit Original-CD und `/nomusic` spielt das Spiel die CD-Musik
- [ ] **XP:** `/shortcut` legt die Desktop-Verknüpfung an, `/uninstall` entfernt alle erzeugten Dateien
- [ ] **Win 10/11:** die neuen DLLs (ohne C-Runtime, ohne SSE2) laufen auch dort wie vorher

## Gold-Musik aus dem CD-Image (`windows/rip-music.cmd`, `anrip.exe`, Commit 9ce98d3)

- [ ] **XP:** `.cue` des Gold-Images auf `rip-music.cmd` ziehen: Ordner wird über `%WINDIR%\DieVölkerGold.ini` gefunden, `Bin\music\Track02.wav` … `Track11.wav` entstehen, Fortschritt im Fenster
- [ ] **XP:** ohne vorherigen Patch (mit `/update:DvGeUpd303.exe`): danach `dvge-patched.exe` vorhanden und spielt im Menü Track02
- [ ] **XP:** zweiter Aufruf bei schon gepatchtem Spiel: meldet „plays this music“, patcht nicht erneut
- [ ] **XP:** großes Image (≈ 650 MB) auf einem PC mit wenig RAM: Speicherbedarf bleibt klein, Dauer notieren
- [ ] **Win 10/11:** dasselbe mit einem Image aus einer Datei pro Track (`Track 02.bin`) und mit CloneCD (`.ccd`)
- [ ] Spiel: Menümusik Track02, Partie Track03 ff., Lautstärkeregler wirkt (WAV statt OGG)

## Release v1.1 (Tag v1.1, Pakete aus GitHub Actions)

- [ ] **XP:** `alien-nations-patch-v1.1-windows.zip` entpacken, `patch-xp.cmd` auf die GOG-Version: Spiel startet mit Musik
- [ ] **Win 10/11:** dasselbe Paket mit `patch.cmd`: Spiel startet, Mehrspieler-Liste findet andere
- [ ] `VERSION` im Paket zeigt `v1.1`

## Release v1.2 (Tag v1.2, Pakete aus GitHub Actions)

- [ ] `alien-nations-patch-v1.2-windows.zip` entpacken, Gold-`.cue` auf `rip-music.cmd` ziehen: Musik und gepatchtes Spiel wie oben
- [ ] Abschnitt „What you need“ der Release-Notizen stimmt mit dem überein, was beim Patchen tatsächlich gebraucht wurde
- [ ] `VERSION` im Paket zeigt `v1.2`

## Gold-Paket ohne CD (Flexbox + OGG-Musik, `tools/make_gold_package.sh`, Commit ca0a877)

Lokales Paket `dist/die-voelker-gold` (nicht im Git): Flexbox-`dvge.exe` (März 2001, ohne Kopierschutz) unverändert, Musik der Gold-CD als OGG über `winmm.dll`.

- [ ] **Linux:** `sh install.sh`, Start über das Menü „Die Völker Gold Edition“ (Proton): Intro, Menü mit Musik Track02, ohne CD
- [ ] **Linux:** Addon-Kampagne „Zeit der Veränderung“ und eine normale Kampagne starten: Karte lädt, Musik Track03 ff. läuft, Schleife nach Track11
- [ ] Musik-Lautstärkeregler in den Einstellungen wirkt; Alt-Tab pausiert und setzt die Musik fort
- [ ] Spiel speichern und laden (Spielstand liegt in `game/savegames`), dabei läuft der gespeicherte Track weiter
- [ ] Outro-Video am Ende einer Kampagne läuft von der Platte
- [ ] **Win 10/11:** `install.cmd` (fragt nach Adminrechten), Desktop-Verknüpfung „Die Voelker Gold“: Spiel startet ohne CD mit Musik aus `bin\music`
- [ ] **Win 10/11:** als normaler Benutzer spielen und speichern (Schreibrechte im Spielordner), `install.cmd -Uninstall` sichert die Spielstände in „Dokumente“
- [ ] Erneutes `install.sh`/`install.cmd` über eine bestehende Installation behält Spielstände und `dv.cfg`
- [ ] **Win 10/11:** Flexbox normal von CD installieren, Gold-`.cue` auf `flexbox-music.cmd` ziehen: Musik (WAV) im Menü und in der Partie, kein CD nötig (Commit 9de0d55)
- [ ] **XP:** dasselbe mit `flexbox-music.cmd`

## Flexbox gepatcht, Editionsschalter (Commit cf445a2)

- [ ] **Linux:** Gold-Paket neu bauen und installieren, Start über das Menü: `dvge-patched.exe` läuft, in den Einstellungen 1920x1080 wählbar, Partie zeigt das breite Bild
- [ ] Mausrad-Zoom und Strg+Mausrad (UI-Größe) in einer Flexbox-Partie; Werte bleiben nach Neustart
- [ ] Mehrspieler über TCP zwischen zwei Flexbox-Installationen (LAN); GOG/3.03 sehen das Spiel nicht
- [ ] `die-voelker-gold --original` startet die unveränderte `dvge.exe` mit Musik; `--debug` schreibt `AN-*.log`
- [ ] **Win 10/11:** `install.cmd`: Verknüpfung startet `dvge-patched.exe`, Firewall-Abfrage beim ersten Mehrspielerspiel
- [ ] **Win 10/11:** `patch.cmd` auf eine normale Flexbox-Installation (von CD): erkennt „Gold Edition Flexbox“ ohne Angabe; `-Edition Gold` lehnt sie ab
- [ ] **XP:** `patch-xp.cmd /edition:flexbox` auf eine Flexbox-Installation; danach `rip-music.cmd` mit der Gold-`.cue`

## Release v1.3 (Tag v1.3, Pakete aus GitHub Actions)

- [ ] **Win 10/11:** `alien-nations-patch-v1.3-windows.zip`: `patch.cmd` auf die GOG-Version wie bisher; `flexbox-music.cmd` auf eine Flexbox-Installation (Musik ohne CD)
- [ ] **XP:** `alien-nations-patch-v1.3-windows-xp.zip`: `patch-xp.cmd` auf die GOG-Version; `flexbox-music.cmd` auf eine Flexbox-Installation; `winmm.dll` lädt unter XP
- [ ] **Linux:** `alien-nations-patch-v1.3-linux.tar.gz`: `tools/make_gold_package.sh` baut das Gold-Paket ohne Repository, `install.sh` und Start mit Musik
- [ ] `VERSION` in allen drei Paketen zeigt `v1.3`

## Release v1.4 (Tag v1.4, Pakete aus GitHub Actions)

- [ ] **Win 10/11:** `alien-nations-patch-v1.4-windows.zip`: `patch.cmd` auf eine Flexbox-Installation erkennt sie und patcht; Mehrspieler zu zweit über LAN mit „Addon: ja“
- [ ] **XP:** `alien-nations-patch-v1.4-windows-xp.zip`: `patch-xp.cmd /edition:flexbox` auf eine Flexbox-Installation
- [ ] **Linux:** `alien-nations-patch-v1.4-linux.tar.gz` ohne Repository: `patch.sh` und `tools/make_gold_package.sh` laufen (Paket brachte `addresses_flexbox.h` vorher nicht mit, Commit c42d576)
      — lokal (2026-11-27): GOG- und Flexbox-EXE gepatcht, Gold-Paket gebaut
- [ ] `VERSION` in allen drei Paketen zeigt `v1.4`

## Automatisch geprüft (kein Playtest nötig)

- `python3 tools/selftest.py`: alle Patch-Varianten, Determinismus, nur erwartete Bytes geändert, Caves gemappt, Importe, Fehlerfälle
- `sh tools/test_oggmm.sh`: 52 MCI/Mixer-Prüfungen unter Wine (stumm über Null-Sink)
- `sh tools/test_oggmm.sh --winmm`: dieselben Prüfungen mit der `winmm.dll`-Variante, als winmm.dll geladen, plus Weiterleitung an die System-WinMM (56 Prüfungen)
- Gold-Paket unter Wine und GE-Proton 11-12 (Xvfb, Null-Sink, frisches Prefix): Menü Track02, Addon-Mission „Zeit der Veränderung“ lädt ohne CD, Track03 per Kreuzkorrelation erkannt; Deinstallation sichert Spielstände
- `sh tools/test_oggmm.sh --volume`: Musikpegel bei 25 % = ¼ (gemessen 0,250)
- `sh tools/test_annet.sh` (auch `--lan`): Finden, Beitreten, 3000 Nachrichten je Richtung in Reihenfolge, Verbindungsabbrüche, Chat, Verlassen
- `sh tools/test_anhook.sh`: nachimplementierte Funktionen gegen den Originalcode aus der lokalen AN.exe (3 Mio. Eingaben, 0 Abweichungen)
- `sh tools/test_anhook.sh --game`: anhook.dll im laufenden Spiel bis zum Hauptmenü (Xvfb, Null-Sink), Verify-Modus ohne Abweichung
- `sh tools/test_proton.sh`: Proton bis zur ersten Tutorial-Mission (Xvfb, Null-Sink), kein Absturz, Musik per Kreuzkorrelation erkannt (Menü Track02, Mission Track03)
- `sh tools/test_anrip.sh`: anrip.exe unter Wine mit erzeugten Images (eine Datei = gleich wie `extract_cd_music.py`, eine Datei pro Track mit MOTOROLA/WAVE und Umlaut-Pfad, CloneCD, Fehlerfälle)
- `node tools/test_patch_xp.js AN.exe`: SHA-256, CUE, WAV-Kopf, Updater-Ausschnitt und alle 16 Feature-Kombinationen des XP-Skripts gegen `edits.json`
- `tools/selftest.py` prüft zusätzlich, dass der Code hinter jedem Cave-Rücksprung unverändert ist (Commit 0174810)
