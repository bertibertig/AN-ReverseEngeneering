# Playtest-Prüfliste

Was beim Anspielen der gepatchten `AN.exe` geprüft werden soll. Jede Änderung
an Patches oder Proxy-DLLs bekommt hier einen prüfbaren Punkt mit Commit-Hash.
Abhaken (`[x]`) erst nach einem Test im echten Spiel, mit Plattform und Datum.

Plattformen: **Win** = Windows 10/11, **Wine** = Wine unter Linux,
**Proton** = Steam/Proton (Spiel als Nicht-Steam-Spiel).

## Vorbereitung

- Gepatchte EXE und die passenden DLLs (`oggmm.dll`, ggf. `antrace.dll`)
  nach `Alien Nations/Bin` kopieren; die Original-`AN.exe` bleibt unverändert.
- Unter Wine/Proton muss `%WINDIR%\AlienNations_usa.ini` mit
  `[SearchPaths] HDDSearchPath=` und `CDSearchPath=` (Spielordner mit `\` am
  Ende) existieren; sonst meldet das Spiel „Couldn't open initialization-file!“.

## Auflösung (`tools/patch_resolution.py`, Commit b3d7cc5)

- [ ] Optionsmenü: Auflösung schaltet 800×600 → 1024×768 → 1920×1080 → 800×600 (Win / Wine / Proton)
- [ ] Beschriftung zeigt „1920 x 1080“ bei der neuen Stufe

## Widescreen / UI-Skalierung (`tools/patch_widescreen.py`, Commit b3d7cc5)

- [ ] 1920×1080: Spiel-UI ist 4:3, gleichmäßig auf 1440×1080 skaliert, links/rechts je 240 px schwarz
- [ ] Hauptmenü und Spielmenü bleiben 800×600; die gewählte Auflösung greift beim Zurückkehren ins Spiel
- [ ] Gespeicherte Auflösung aus `savegames\an.cfg` bleibt nach Neustart erhalten
- [ ] Mausklicks treffen die skalierten Buttons (Mauskoordinaten nicht geprüft!)
- [ ] Kartenansicht/Hintergrund-Container korrekt skaliert, kein Absturz beim Spielstart
- [ ] Hauptmenü wird nicht doppelt/verschoben gezeichnet (unter Xvfb mit 24 Bit erschien das Menü
      zweimal nebeneinander, das Intro nur oben links; vermutlich Xvfb/16-Bit-DirectDraw, auf echtem Bildschirm prüfen)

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

## Automatisch geprüft (kein Playtest nötig)

- `python3 tools/selftest.py`: alle Patch-Varianten, Determinismus, nur erwartete Bytes geändert, Caves gemappt, Importe, Fehlerfälle
- `sh tools/test_oggmm.sh`: 52 MCI/Mixer-Prüfungen unter Wine (stumm über Null-Sink)
- `sh tools/test_oggmm.sh --volume`: Musikpegel bei 25 % = ¼ (gemessen 0,250)
- `sh tools/test_anhook.sh`: nachimplementierte Funktionen gegen den Originalcode aus der lokalen AN.exe (3 Mio. Eingaben, 0 Abweichungen)
- `sh tools/test_anhook.sh --game`: anhook.dll im laufenden Spiel bis zum Hauptmenü (Xvfb, Null-Sink), Verify-Modus ohne Abweichung
