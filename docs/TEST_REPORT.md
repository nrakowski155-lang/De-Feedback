# Test Report

Ausgeführt am 2026-12-13 in der Linux-VM.

## Befehl

```
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic \
    -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp -o /tmp/defb_tests && /tmp/defb_tests
```

Zusätzlich: `-fsyntax-only` mit `-Wall -Wextra` für
`Source/PluginProcessor.cpp` und `Source/PluginEditor.cpp` gegen JUCE 8.0.9
(fehlerfrei, mit den `JucePlugin_*`-Defines aus `CMakeLists.txt`).

## Ergebnis

| Bereich | Checks | Ergebnis |
| --- | --- | --- |
| Gesamt | 171 | **0 Fehler** |
| ResonanceNet-S | 6 | C++-Inferenz = PyTorch (1,8e-7), 8,30 ms/Patch, Hold-out-Referenz |
| Ablation (48 kHz) | 3 | Netz F1 1,00 / FPR 0,00, Heuristik F1 0,67 / FPR 1,00 (32 Engine-Patches) |
| Hochrate 96/192 kHz | 24 | Patch-Fenster 1,365 s, FFT 4096/8192, Ablation F1 1,00 / FPR 0,00 |
| History/Filter-Datei | 11 | Ereignisse, CSV/JSON, Filter-CSV-Roundtrip |

Enthalten sind unter anderem:

* Erkennung: 90 Hz bis 15 kHz, 44,1/48/96/192 kHz, Blöcke 1–2048, Stille,
  NaN/Inf, gegenphasiges Stereo.
* Geschlossener Kreis: ohne Plugin 0,252, mit Plugin 0,000; erste Reaktion
  **70 ms**; Spitze mit Plugin nicht höher als ohne (1,06 vs. 1,07).
* Negativer Korpus (synthetisch): Orgel, Gesang, Klavier, Streicher,
  Glissando, Pfeifton mit Vibrato, Raumresonanz, Programm-Anstieg, gehaltener
  Ton unter dem Programm, Stille, Rauschen → **0 Notches**.
* G13-Regression: Demo-Bett ohne Howls bei drei Pegeln → 0 Notches.
* Filter: Antworttest im Manual-Modus, Auto-Q, Tiefe, Löschen, Sperren,
  Kopplung an das Spektrum.
* KI: Vertragstest, Maskenpfad, identische Frequenzwahl mit und ohne Maske.
* Neuronales Modell: drei Hold-out-Patches gegen die PyTorch-Ausgabe,
  Bandmaske und Clip-Kopf, Inferenzbudget, Worker-Pfad ohne Fehlauslösung auf
  8 s Musik.
* Ablation auf 32 echten Engine-Patches: 16 wachsende Resonanzen, 8 Musik,
  8 gehaltene harmonische Töne. Das Netz trennt sie (F1 1,00), die Heuristik
  markiert jede gehaltene Harmonische (FPR 1,00).
* **Sample-Rate-Normierung der KI**: Bei 48/96/192 kHz wird der Patch auf
  256 Frames × 5,33 ms = 1,365 s gehalten (Frame-Dezimierung 1/2/4). Die
  KI-FFT nutzt 2048/4096/8192 Punkte, damit auch das Analysefenster bei allen
  Raten ~42,7 ms lang ist. Nach 1 s sind die ältesten Patch-Frames noch leer,
  die neuesten gefüllt; die Analyse läuft mit **15,8×** (96 kHz) und **7,6×**
  (192 kHz) Echtzeit auf 2 vCPUs.
* **Hochraten-Ablation**: je 6 positive und 6 negative echte Engine-Patches
  bei 96 und 192 kHz. ResonanceNet-S: Precision/Recall/F1 **1,00**, FPR
  **0,00** (Musik und gehaltene Harmonische je 0 Fehlalarme). Kleiner
  synthetischer Korpus, kein Feldsatz.
* **Feedback History**: Erkennung, Frequenz, Release und CLEAR werden
  aufgezeichnet; CSV und JSON enthalten Kopfzeile/Schema und alle Ereignisse;
  die History lässt sich leeren.
* **Filter Manager**: Filter-CSV mit Frequenz, Q, Tiefe, Manuell- und
  Sperr-Flag wird vollständig zurückgelesen; Semikolon und Kommentarzeilen
  werden akzeptiert.

## Nicht ausgeführt (Blocker)

* pluginval lokal nicht ausgeführt; CI-Lauf `49097041288` (Commit `2cbf62d`)
  fährt Stufe 5 grün. Stufe 8/10 bleibt offen.
* AU-Val lief in derselben CI grün; VST3-Validator, GUI-Renderingtest und
  Accessibility-Test nicht. Das neue Manager-Panel ist nur mit
  `-fsyntax-only` geprüft, nicht gerendert.
* Sanitizer-Läufe (ASan/UBSan/TSan) — nicht in dieser CI-Stufe.
* Realer Hörtest, echte Raum-/Gesangsaufnahmen und ein Hold-out auf echten
  Bühnen — keine lizenzierten Aufnahmen und keine Hardware in der VM.
* M3-Inferenz p95 — nur 2 vCPUs hier; gemessen sind 8,30 ms/Patch.
* 32 Instanzen und 24-Stunden-Lauf — keine Hardware.

Diese Punkte sind in `docs/RELEASE_READINESS.md` als Blocker geführt.
