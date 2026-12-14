# Production Audit — De-Feedback 1.2.0

Stand: 2026-12-13. Grundlage: vollständiger Durchsicht des Repository-Stands,
der DSP-Engine, des Prozessors, der Oberfläche, der KI-Komponenten, der
Trainingspipeline, der Tests, der CMake-Konfiguration, der GitHub-Actions und
der Installer-Skripte.

## 1. Aufbau des Projekts

| Bereich | Datei(en) | Zustand |
| --- | --- | --- |
| DSP-Engine | `Source/dsp/DeFeedbackEngine.h/.cpp` | vollständig, ohne JUCE-Abhängigkeit, 224 Checks |
| Biquad | `Source/dsp/DeFeedbackEngine.cpp` (`makePeaking`, `processBiquad`) | numerisch geprüft (Frequenzgang, Extremwerte) |
| KI-Maske | `Source/ai/MaskModel.h/.cpp`, `Source/ai/NeuralMaskModel.cpp` | Vertrag, eingebettete Gewichte, Inferenz im Hintergrund-Thread, DSP-Fallback aktiv |
| Plugin-Prozessor | `Source/PluginProcessor.h/.cpp` | Zustand, Parameter, Automation, State-Roundtrip |
| Oberfläche | `Source/PluginEditor.h/.cpp`, `Source/SpectrumDisplay.*` | Spektrum, Filtergrafik, Regler, Statuszeile, Manager-Panel (Filter + History) |
| Standalone | `Source/StandaloneApp.cpp` | Audio-Geräte, Auswahl, Grundbedienung |
| Tests | `tests/dsp_test.cpp`, `tests/NeuralReference.h` | 224 Checks inkl. Modell-Referenz, Ablation, Hochrate, History, Filter-CSV und Echtzeit-Allokation |
| Build/CI | `CMakeLists.txt`, `.github/workflows/build-macos.yml` | Universal-Build, pluginval, Installer, Rolling-Release |
| Installer | `packaging/` | PKG (macOS), Uninstaller-Skript |

## 2. Gefundene Probleme und ihr Status

| ID | Problem | Status | Nachweis |
| --- | --- | --- | --- |
| G13 | Musikalische Resonanz (949,85 Hz / 967,75 Hz im Demo-Bett) wurde als Feedback bestätigt | behoben | `testChordChangeNoFalsePositive`: 0 Notches bei 1,0 / 0,25 / 0,063 Pegel |
| R1 | Analyse auf Mono-Summe: gegenphasige Howls verschwanden | behoben | duale Analyse, binweises Maximum; `testAntiPhaseStereo` |
| R2 | Start-Transient des Streams sah wie Wachstum aus (Glissando-Fehlalarm) | behoben | Warm-up von 10 Analyseframes (~53 ms), danach erst Tracking |
| R3 | „Long steady“ war ohne Mindesthistorie immer wahr | behoben | `freqCount >= 10`, `stationary` zusätzlich `>= 12` und Spreizung < 3,5 % |
| R4 | KI-Vertrauen allein konnte einen Filter auslösen | behoben | `aiStrong` verlangt jetzt `longSteady` und Evidenz ≥ 4,5 |
| R5 | Antworttest maß den Detektor statt des Filters | behoben | `Mode::Manual` (keine Erkennung, keine Ducking-Absenkung) |
| R6 | Kein reiner Analysebetrieb | behoben | `Mode::Analyze`: erkennt, verändert das Audio nicht |
| R7 | Notch bei fehlendem Filterplatz löste breitbandige Absenkung aus | behoben (Antworttest) | Manual-Modus misst den Filter isoliert |

## 3. Architektur- und Performance-Befunde

* Die Engine läuft ohne JUCE und ohne Allokation im Audio-Callback; die
  KI-Inferenz läuft im Hintergrund-Thread, das Ergebnis wird als Snapshot
  veröffentlicht (Seqlock-Muster, `Revision`-Zähler).
* Messung: 8 s Stereo mit drei aktiven Notches in 0,19 s → **41,8× Echtzeit**
  auf einem Kern (g++ `-O2`, Linux-VM). Das ist weniger als der frühere Wert
  (~45×) und der Preis für die zweite FFT-Stufe pro Kanal und Frame.
* Zustand: Session-/Preset-Speicherung über `ValueTree`, permanente Filter
  werden mitgespeichert, `getSavedNotches` liefert nur gesperrte Filter.
* Keine Mutex-Sperre, keine Datei-, Netzwerk- oder Log-Operation und keine
  Allokation im Audio-Callback gefunden. Die History nutzt ein Seqlock, der
  Filter-Manager sendet nur Kommandos über die bestehende Queue.

## 4. Nicht prüfbare Punkte in dieser Umgebung

* Kein macOS/Xcode: kein vollständiger JUCE-Build, keine GUI-Darstellung, kein
  AU-/VST3-Validator-Lauf, kein Hörtest. Die JUCE-Übersetzungseinheiten wurden
  mit `-fsyntax-only` gegen JUCE 8.0.9 geprüft (fehlerfrei).
* Keine echten Raumaufnahmen: kein praxisvalidiertes KI-Modell.
* Keine Apple-Zertifikate: keine Signatur/Notarisierung.
* Windows/AAX/CLAP: in dieser Umgebung nicht baubar.

## 5. Widersprüchliche oder veraltete Dokumentation

`README.md`, `docs/resonance-ai.md` und `docs/professional-review.md` nannten
72 Checks und den offenen Fehlalarm G13. Beide Angaben sind auf den aktuellen
Stand (224 Checks) und den behobenen Fehlalarm aktualisiert worden.
