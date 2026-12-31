# Anachronaut Player – Projektnotizen

Diese Datei ist eine Übergabe für spätere Arbeitssitzungen. Die ausführliche Anleitung steht in `README.md`.

## Projekt und bestätigter Stand

- Repository: `https://github.com/acealive75/anachronaut-player`
- Ziel: natives CLAP-Instrument für Windows 11 und REAPER 7
- PR #1 wurde nach erfolgreichen Tests in `main` gemergt.
- Merge-Commit: `4f68d0f38135f47613de4bd0eb41cdf4fb8ebb94`
- Vom Nutzer getesteter Entwicklungsstand: `7eb13e3`; dieser Stand wurde anschließend über PR #1 gemergt
- Windows-/MSVC- und Linux-CI waren vor dem Merge erfolgreich.
- Der Nutzer hat die Wiedergabe und die GUI in REAPER bestätigt.

## Arbeitsplatz des Nutzers

- Windows 11, REAPER 7 (zuletzt gesehen: 7.86)
- Visual Studio 2026 Community, Developer Command Prompt x64
- MSVC 19.52.37032, CMake 4.5.2, Git 2.56.1
- Projektordner: `K:\anachronaut-player`
- Installation: `%LOCALAPPDATA%\Programs\Common\CLAP\anachronaut.clap`
- Die installierten Werkzeuge funktionieren; nichts ohne Grund neu installieren.
- Kommunikation bitte auf Deutsch, ruhig und in kleinen, nachvollziehbaren Schritten.

## Vom Nutzer praktisch getestete Instrumente

- **Novachord Octave Strings:** Sample-Pfade mit Leerzeichen ohne Anführungszeichen und führendem Backslash.
- **Darkblack:** umfangreiche Haupt-SFZ mit rekursiven `controls/`- und `maps/`-Includes sowie vier Round-Robin-Samples pro Note.
- Sforzando diente als funktionierender Vergleich.
- Die Darkblack-Dateien verwenden zusätzlich viele CC-, Filter-, Vibrato-, Mono- und Release-Funktionen. Deren vollständige Sforzando-Kompatibilität ist nicht zugesagt.

## Implementierte Grundlage

- SFZ- und WAV-Wiedergabe, Mono/Stereo, PCM 16/24/32 Bit und Float 32/64 Bit
- Rekursive `#include`-Expansion; relative Pfade beziehen sich auf die Haupt-SFZ
- Wiederholte Includes, Includes hinter Headern in derselben Zeile und Zykluserkennung
- Sample-Pfade mit Leerzeichen, auch ohne Anführungszeichen
- Fallback für führende Windows-Backslashes
- Korrekter Wechsel der Bereiche `<global>`, `<master>`, `<group>` und `<region>`
- Fehlendes `seq_position` bedeutet gemäß SFZ-Standard Position 1; ausdrückliche `0` bleibt ein Sonderfall
- Round Robin, Loop-Modi, Key-/Velocity-Bereiche, Transpose/Tune/Volume
- Attack-/Release-Offsets in Millisekunden
- 64 Stimmen und 64 Round-Robin-Gruppen, feste Speicherbereiche im Audio-Pfad
- CLAP- und MIDI-Noten, Stereo-Ausgabe, Projekt-State mit SFZ-Pfad und Reglerwerten
- Große, skalierbare Win32-GUI in Dunkelgrau/Orange mit SFZ-Dateidialog

## Bewusst begrenzt

- Kein SF2
- Keine vollständige SFZ- oder Sforzando-Kompatibilität
- `#define` und viele erweiterte Opcodes werden nicht ausgewertet
- CC-Bedingungen, Filter, LFOs, komplexe Hüllkurven, `trigger=release`, `group`/`off_by` und weitere Modulationsfunktionen sind nur begrenzt oder nicht implementiert
- Round Robin ist gegenüber allen SFZ-Playern vereinfacht
- Unter Linux gibt es nur einen GUI-Stub; die echte GUI ist Win32
- Ein offizieller `clap-validator`-Lauf wurde nicht erfolgreich durchgeführt

## Bereits behobene Fehler – nicht wieder einbauen

1. Sample-Pfade wurden bei Leerzeichen ohne Anführungszeichen abgeschnitten.
2. Führende Backslashes wurden nicht kompatibel genug aufgelöst.
3. `#include` wurde ignoriert; dadurch fand die Haupt-SFZ keine Regionen.
4. Alte Header-Werte wurden fälschlich in neue `<global>`-/`<master>`-/`<group>`-Blöcke übernommen.
5. Fehlendes `seq_position` wurde wie `0` statt wie der Standardwert `1` behandelt.

## Build, Test und Installation unter Windows

REAPER vor dem Überschreiben der installierten CLAP-Datei schließen.

```bat
cd /d K:\anachronaut-player
git checkout main
git pull --ff-only
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
copy /y "K:\anachronaut-player\build\Release\anachronaut.clap" "%LOCALAPPDATA%\Programs\Common\CLAP\anachronaut.clap"
```

Erwartetes Testergebnis: `100% tests passed, 0 tests failed out of 3`.

## Separates Vorgängerprojekt

**Transponaut MIDI** ist ein eigenes, bereits vom Nutzer getestetes CLAP-MIDI-Transpose-Plug-in:
`https://github.com/acealive75/transponaut-clap`

Nicht mit Anachronaut vermischen und nicht ohne neuen Auftrag erneut bearbeiten.

## Sinnvolle nächste Aufträge

Erst nach ausdrücklichem Wunsch des Nutzers: SF2, weitere SFZ-Opcodes, CC-Bedingungen, `trigger=release`, `offset`/`delay`, offizielle CLAP-Validierung oder zusätzliche GUI-Funktionen.
