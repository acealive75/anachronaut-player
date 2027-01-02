# Anachronaut Player

Anachronaut Player ist ein natives CLAP-Instrument für Windows 11 und REAPER 7. Die erste Version spielt SFZ-Instrumente mit WAV-Samples ab, unterstützt Round Robin und bietet Attack-/Release-, Loop-, Panorama- und Volume-Regler in einem schlichten dunklen Orange-Design. Die kompakte **840 × 620 Pixel** große Oberfläche enthält eine mausspielbare Klaviatur und einen horizontalen Output-Meter.

![Anachronaut Player mit SFZ-Ladefunktion, Reglern und Klaviatur](docs/Anachronaut-GUI.png)

**SF2 ist in dieser Version nicht enthalten.** Es handelt sich außerdem um einen bewusst begrenzten SFZ-Player, nicht um eine vollständige Implementierung jedes SFZ-Opcodes.

## Funktionen der ersten Version

- SFZ-Dateien und referenzierte WAV-Samples von der Festplatte laden
- Rekursive `#include`-Dateien mit Pfaden relativ zur Haupt-SFZ, einschließlich wiederholter Includes
- Relative Sample-Pfade, `default_path`, Leerzeichen in Dateinamen – auch ohne Anführungszeichen – und führende Windows-Backslashes
- Korrekte Vererbung und Trennung von `<global>`, `<master>`, `<group>` und `<region>`
- Key-/Velocity-Bereiche, `pitch_keycenter`, `transpose`, `tune` und `volume`
- `ampeg_attack` und `ampeg_release`
- Round Robin über `seq_length` und `seq_position`
- Loops: `no_loop`, `one_shot`, `loop_continuous` und `loop_sustain`
- Globaler Loop-Modus **Auto / Ein / Aus** für alle Samples
- Bis zu 64 Stimmen und 64 unabhängige Round-Robin-Gruppen
- Stereo-Audioausgabe mit globalem Panorama-/Balance- und Volume-Regler, CLAP- und MIDI-Noten
- Sustain-Pedal (**CC64**) und Sostenuto-Pedal (**CC66**) mit Anzeigen über der Klaviatur
- Horizontaler 24-Segmente-Output-Meter nach der polyphonen Summierung und hinter dem Volume-Regler
- 76-Tasten-Klaviatur (**A0–C7**) mit MIDI-Anzeige, Mausanschlag und Glissando
- Attack- und Release-Offset in Millisekunden, auch während des Spielens veränderbar
- Speichern des SFZ-Pfads und aller sieben Regler-/Schalterwerte im REAPER-Projekt und in FX-Preset-Dateien über CLAP-State
- Skalierbare Win32-Oberfläche mit Dateidialog

Die Attack-/Release-Regler addieren ihre Zeit zu den Werten aus der SFZ-Datei. `Attack +` reicht von 0 bis 2000 ms, `Release +` von 0 bis 5000 ms. Doppelklick setzt einen Regler auf 0. Das Mausrad verändert ihn um 10.

Der **Loop-Modus** wirkt global auf alle geladenen Regionen:

- **Auto:** Vorhandene SFZ-Loop-Einstellungen und eingebettete WAV-Loops werden verwendet. Fehlt `loop_mode` in der SFZ, gilt ein gültiger eingebetteter Vorwärts-Loop als `loop_continuous`. Ausdrückliche SFZ-Angaben und eigene Loop-Grenzen haben Vorrang vor den WAV-Metadaten.
- **Ein:** Jedes Sample loopt. Vorhandene gültige Loop-Punkte werden verwendet; ohne gültige Loop-Punkte loopt das ganze Sample. Bei `one_shot` führt das Loslassen der Taste nun in die Release-Phase, damit die Stimme nicht endlos weiterläuft.
- **Aus:** Kein Sample loopt; die sonstige Hüllkurven- und `one_shot`-Logik bleibt bestehen.

Bei **Ein** wird die Loop-Naht mit einer automatischen Equal-Power-Überblendung von etwa 10 ms weicher gemacht. Das Loop-Ende wird dabei in den Loop-Anfang überblendet. **Auto** behält das ursprüngliche SFZ-Loop-Verhalten ohne zusätzliche Überblendung. Bei Loops mit weniger als vier Sample-Frames wird die Überblendung zum Schutz übersprungen.

Der **Panorama-Regler** reicht von 100 % links über **Mitte** bis 100 % rechts. Er arbeitet als Balance-Regler: In der Mitte bleiben beide Kanäle unverändert, nach links wird der rechte Kanal leiser und nach rechts der linke. Doppelklick setzt ihn auf Mitte. Das Mausrad verändert ihn um 5 %.

Der **Volume-Regler** reicht von **−60 bis +12 dB** und steht standardmäßig auf **0 dB**. Er wird erst nach der Summierung aller gleichzeitig spielenden Stimmen angewendet und senkt damit auch bei mehrstimmigem Spiel den gesamten Stereo-Ausgang. Doppelklick setzt ihn auf 0 dB, das Mausrad verändert ihn um 0,5 dB.

Der **horizontale Output-Meter** sitzt im unteren Teil des Volume-Strahls und misst erst **nach der Summierung aller Stimmen und nach Volume**. Seine 24 Segmente verwenden die Orange-/Rot-Darstellung von Bandido und ein Abklingverhalten von etwa **180 ms**. Der Meter-Streifen ist nur eine Anzeige; Ziehen, Doppelklick und Mausrad darauf verändern Volume nicht.

Die **Klaviatur** umfasst **76 Tasten von A0 bis C7**. Eingehende CLAP- und MIDI-Noten lassen die entsprechende Taste orange beziehungsweise rot aufleuchten. Nach Note-off klingt die Markierung über etwa **180 ms** linear ab. Die Tastatur ist auch mit der Maus spielbar: Ein Klick startet eine Note, Loslassen beendet sie, und Ziehen über die Tasten erzeugt Glissando. Die vertikale Mausposition bestimmt die Velocity. Mausnoten werden über eine Warteschlange sicher im Audio-Thread ausgeführt und spielen das geladene interne Instrument direkt; sie werden **nicht als MIDI-Events in die REAPER-Spur geschrieben**. Beim Loslassen, Verlust der Maus-Capture, Ausblenden oder Schließen des Fensters wird eine offene Mausnote beendet.

Der Schalter **LATCH: AUS/EIN** im Kopfbereich aktiviert ein Toggle-Latch. Bei aktiviertem Latch startet das erste Note-on eine Note, die nach dem physischen Note-off weiterklingt. Ein erneutes Note-on derselben Taste löst sie. Das gilt für CLAP-, MIDI- und Mausnoten. Das Ausschalten des Schalters gibt alle gelatchten Noten frei; All-Notes-Off, Transport-Sprünge, Reset und Stoppen räumen den Latch-Zustand ebenfalls auf. Die Schalterstellung ist als **CLAP-Parameter ID 6** automatisierbar und wird zusammen mit den übrigen Einstellungen im DAW-Projekt und in FX-Preset-Dateien gespeichert. Die momentan gelatchten Noten selbst werden nicht als Performance-Zustand gespeichert.

Der direkt danebenstehende Schalter hat die Auswahl **Velocity: An** und **Velocity: 127**. **Velocity: An** ist die Standardeinstellung und lässt die eingehende Anschlagstärke einschließlich der SFZ-Velocity-Layer unverändert. Bei **Velocity: 127** erhält jede neue CLAP-, MIDI- und Mausnote feste Velocity **127**; dadurch werden auch stets die für volle Velocity vorgesehenen Layer ausgewählt. Bereits klingende Noten werden beim Umschalten nicht verändert. Auch diese Schalterstellung ist als **CLAP-Parameter ID 7** automatisierbar und wird zusammen mit den übrigen Einstellungen im DAW-Projekt und in FX-Preset-Dateien gespeichert.

**Sustain (CC64)** hält Noten nach dem Loslassen der Taste, solange das Pedal gedrückt ist. **Sostenuto (CC66)** erfasst dagegen nur die Noten, die im Moment des Pedaldrucks bereits gehalten werden; später gespielte Noten werden nicht mit erfasst. Werte ab 64 gelten als gedrückt, kleinere Werte als losgelassen. Beide Pedale arbeiten pro MIDI-Kanal unabhängig. Die Lampen **SUSTAIN** und **SOSTENUTO** rechts über der Klaviatur zeigen an, ob das jeweilige Pedal auf mindestens einem Kanal gedrückt ist. All-Notes-Off beendet die aktuellen Stimmen; die Anzeige eines physisch noch gedrückten Pedals bleibt bis zu seinem Loslassen bestehen. Stop und Reset löschen die Pedal-Anzeigen. Pedal- und Latch-Haltefunktionen können sich überlagern; eine Note wird freigegeben, wenn keine Haltefunktion mehr aktiv ist. Pedalzustände werden nicht im Projekt-State gespeichert oder automatisiert.

Attack, Release, Loop-Modus, Panorama, Volume, Latch und Velocity lassen sich über CLAP automatisieren. Alle sieben Einstellungen werden zusammen mit dem SFZ-Pfad im REAPER-Projekt und beim Speichern eines FX-Presets über denselben CLAP-State gespeichert. Der aktuelle State verwendet **Version 4** mit einem 68-Byte-Header plus Pfadtext. Projekt-Stände und Presets der Versionen 1–3 bleiben lesbar; für die damals noch nicht vorhandenen Schalter gelten **Latch = Aus** und **Velocity = An**.

Beim Laden einer anderen SFZ-Datei bleiben **alle sieben Einstellungen unverändert**. Es werden nur das Instrument und sein gespeicherter Pfad gewechselt. Das gilt sowohl für direktes Laden als auch für einen Ladevorgang, der einen Audio-Neustart des Plug-ins erfordert.

## Unterstützte WAV-Formate

- RIFF/WAVE, mono oder stereo
- PCM mit 16, 24 oder 32 Bit
- IEEE Float mit 32 oder 64 Bit
- Extensible-WAV mit PCM-Subformat
- Eingebettete Vorwärts-Loops (Typ 0) aus dem RIFF-`smpl`-Chunk
- Sample-Raten von 1 bis 384000 Hz
- Maximal 512 MiB pro WAV-Datei

RF64, Wave64, komprimierte Formate, PCM8 und mehr als zwei Kanäle werden nicht unterstützt. Bei den eingebetteten `smpl`-Loops wird der erste Loop-Eintrag verwendet, sofern er ein Vorwärts-Loop ist; rückwärts und alternierend laufende Loops werden derzeit ignoriert.

## Wichtig: SFZ-Grenzen

Diese Version ist für übersichtliche SFZ-Instrumente gedacht. Nicht implementiert sind unter anderem:

- SF2 und andere Soundfont-Formate
- generierte Samples wie `sample=*sine`
- `#define` und andere Präprozessor-Anweisungen außer `#include`
- Filter, LFOs, zusätzliche Hüllkurven, Effekte und Modulationsmatrix
- `ampeg_decay`, `ampeg_sustain`, `ampeg_hold` und weitere Hüllkurven-Parameter
- Sample-Offsets, alternative Endpunkte, Release-Trigger und Crossfades
- `group`/`off_by`-Logik, spezielle Trigger-Bedingungen und viele weitere SFZ-Opcodes
- die vollständige Round-Robin-Semantik aller SFZ-Player

Unbekannte Opcodes werden nicht ausgewertet. `#include` wird bis zu 32 Ebenen tief expandiert; die expandierte Datei darf höchstens 64 MiB groß sein. Fehlende Includes erzeugen einen Hinweis, Include-Zyklen werden abgelehnt. Round Robin wird vereinfacht über Sequenzlänge und Key-Bereich gruppiert; Velocity-Layer an derselben Sequenzposition können gemeinsam spielen. Ein fehlendes `seq_position` gilt gemäß SFZ-Standard als Position 1; ausdrückliches `seq_position=0` wird bei `seq_length > 1` übersprungen. Bitte teste dein konkretes SFZ deshalb zuerst in REAPER.

Beim Laden während der Audio-Wiedergabe wird ein Neustart des Plug-ins beim Host angefordert. Das ist notwendig, damit die Sample-Daten nicht gleichzeitig vom Audio-Thread und vom Lade-Thread verändert werden. In REAPER kann dabei kurz die Wiedergabe unterbrochen werden.

Der gespeicherte Projekt-State und das FX-Preset enthalten den **Pfad** zur SFZ-Datei, nicht die Samples selbst. Verschiebst du SFZ oder WAV-Dateien, muss der Pfad im Projekt beziehungsweise Preset entsprechend wieder stimmen.

## Voraussetzungen unter Windows 11

Du brauchst:

1. Visual Studio 2026 Community mit der Workload **Desktopentwicklung mit C++** (MSVC und Windows SDK)
2. CMake
3. Git
4. REAPER 7

Beim ersten CMake-Lauf wird das CLAP SDK 1.2.2 automatisch heruntergeladen. Dafür ist eine Internetverbindung nötig.

## Build auf deinem PC

Öffne über das Startmenü die Verknüpfung **Developer Command prompt for VS**. Wenn du den aktuellen Entwicklungsbranch testen möchtest:

```bat
cd /d K:\plugin-work
git clone https://github.com/acealive75/anachronaut-player.git
cd /d K:\plugin-work\anachronaut-player
git checkout vibe/settings-state-53d9b8
cmake -S . -B build-release -A x64
cmake --build build-release --config Release --parallel
ctest --test-dir build-release -C Release --output-on-failure
```

Nach einem Merge in `main` kannst du statt des Branches einfach den Standardbranch verwenden. Das Ergebnis liegt unter:

```text
K:\plugin-work\anachronaut-player\build-release\Release\Anachronaut.clap
```

## Windows-Release-Paket

Die GitHub-Actions erzeugen unter Windows ein ZIP mit `Anachronaut.clap`, dieser README sowie `LICENSE.txt`, `CLAP-LICENSE.txt` und `THIRD_PARTY_NOTICES.md`. Das Paket enthält **keine SFZ-Instrumente und keine WAV-Samples**. Der GUI-Screenshot liegt unter `docs/Anachronaut-GUI.png` und kann auch auf der Release-Seite verwendet werden.

## Installation für REAPER

Beende REAPER vor dem Kopieren vollständig. Danach im gleichen Entwickler-Eingabefenster:

```bat
if not exist "%LOCALAPPDATA%\Programs\Common\CLAP" mkdir "%LOCALAPPDATA%\Programs\Common\CLAP"
if exist "%LOCALAPPDATA%\Programs\Common\CLAP\anachronaut.clap" del /q "%LOCALAPPDATA%\Programs\Common\CLAP\anachronaut.clap"
copy /y "K:\plugin-work\anachronaut-player\build-release\Release\Anachronaut.clap" "%LOCALAPPDATA%\Programs\Common\CLAP\Anachronaut.clap"
```

Danach:

1. REAPER neu starten.
2. Falls das Plug-in nicht erscheint, in den REAPER-Einstellungen den CLAP-Plug-in-Scan beziehungsweise Cache neu ausführen.
3. Eine Instrumentenspur erstellen und **Anachronaut Player** als FX laden.
4. Im Plug-in-Fenster **SFZ LADEN …** wählen und eine `.sfz`-Datei öffnen.
5. MIDI-Noten auf der Spur abspielen oder die Klaviatur im Plug-in-Fenster mit der Maus spielen.

Die Installationsdatei liegt dann typischerweise unter:

```text
C:\Users\<dein-benutzername>\AppData\Local\Programs\Common\CLAP\Anachronaut.clap
```

## Tests und Entwicklung

Die Tests decken den SFZ-Parser, WAV-Formate und eingebettete WAV-Loops, Round Robin, Loops, Loop-Übersteuerung und Loop-Überblendung, Panorama, **Volume nach der polyphonen Summierung**, Hüllkurven, Stimmenbegrenzung, CLAP-Metadaten, Mausrad-Schrittweiten, MIDI-/CLAP-Noten, **Velocity-Override für CLAP, MIDI und Maus einschließlich Layer-Auswahl**, **Sustain und Sostenuto einschließlich Kanaltrennung und GUI-Anzeigen**, sample-genaue Verarbeitung, Preset-Roundtrips aller sieben Einstellungen, aktuelle und ältere Projekt-Stände (Versionen 1–4), parametererhaltende SFZ-Wechsel mit und ohne Audio-Neustart sowie Parameter-Übertragung ab. Für die Oberfläche werden die **840 × 620 Pixel**, das Aufleuchten externer Noten, mausgespielte Noten über die Audio-Warteschlange, der **Post-Volume-Meter** und die etwa **180 ms** langen Abklingphasen geprüft.

Unter Linux ist die Oberfläche bewusst nur ein Stub; der Windows-Build enthält die echte Win32-Oberfläche. Die GitHub-Actions führen Builds und Tests mit MSVC unter Windows und mit GNU C++ unter Linux aus.

Ein offizieller `clap-validator`-Lauf und ein praktischer Test in deiner REAPER-Installation sind separat durchzuführen. Die automatisierten Tests ersetzen diesen Praxis-Test nicht.

## Lizenz und Drittanbieter

Der eigene Anachronaut-Code steht unter der **MIT-Lizenz** in `LICENSE.txt`. Du darfst den Code verwenden, kopieren, verändern, in eigene Projekte einbauen, veröffentlichen, weitergeben, unterlizenzieren und verkaufen, solange der Copyright-Hinweis und die Lizenzbedingungen erhalten bleiben.

Das CLAP SDK 1.2.2 steht ebenfalls unter der MIT-Lizenz. Siehe `THIRD_PARTY_NOTICES.md` und `CLAP-LICENSE.txt`.

**Es werden keine SFZ-Instrumente oder WAV-Samples mitgeliefert.** Für von dir geladene SFZ- und WAV-Inhalte gelten die jeweiligen Rechte und Lizenzbedingungen der Instrumentsanbieter.
