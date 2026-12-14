# Entwicklungsstand

Stand: 2026-12-14. Nächster Schritt steht am Ende.

## Phase

Phase 1 (Grundlagen und Fehlerbehebung) abgeschlossen. Phase 2 (DSP
Professional) teilweise: Music Guard, Prädiktion, Filterqualität,
Kanalverarbeitung. Phase 6–10 (Modell, Training, Export, C++-Integration)
für ResonanceNet-S abgeschlossen. Phase 3 ist für Filter Manager und Feedback
History und Raumprofile als CSV umgesetzt; die Plattformpunkte bleiben offen.

## Abgeschlossen und verifiziert

* Repository-Audit (`docs/PRODUCTION_AUDIT.md`).
* Testbasis: 224 DSP-Checks plus 58 State-Checks, 0 Fehler (Befehle in
  `docs/TEST_REPORT.md`).
* ResonanceNet-S trainiert (104 609 Parameter), in C++ eingebettet und gegen
  PyTorch geprüft (max. Abweichung 1,8e-7). Hold-out: Band-F1 0,865,
  Clip-FPR 0,021. Ablation im DSP-Pfad: F1 1,00, FPR 0,00.
* 18 Werkspresets statt fünf.
* G13 behoben, Regression im Korpus.
* Analyse je Kanal, Warm-up, Stabilitätstore, KI nur als Zusatz.
* Modi `Analyze` und `Manual` in Engine, Parameterliste und Oberfläche.
* KI-Patch bei 96/192 kHz auf das Trainingsfenster normiert (Dezimierung
  1/2/4, AI-FFT 2048/4096/8192); Hochraten-Ablation F1 1,00/FPR 0,00.
* Feedback History im Engine-Ringpuffer, CSV/JSON-Export im Manager-Panel.
* Filter Manager als Liste mit Mehrfachauswahl, Duplizieren, Sperren,
  Gruppenlöschen, Sortieren, CSV-Import/Export und Undo/Redo.
* JUCE-Übersetzungseinheiten mit `-fsyntax-only` geprüft (weiterhin ohne
  GUI-Lauf).
* Host-State-Roundtrip: Codec lokal mit 28 Checks; der volle Test gegen den
  `DeFeedbackAudioProcessor` (Parameter, Presets, Notches, `processBlock` ohne
  Allokation) ist das CMake-Ziel `defb_state_tests` und läuft mit 30 Checks in
  der macOS-CI.

## Offen (Auszug)

* Sanitizer, GUI-/Accessibility-Tests und der Hörtest: brauchen macOS bzw.
  echte Aufnahmen.
* Raumprofile: CSV-Export/Import im Manager vorhanden; ein Profilbrowser mit Namen/Kategorien fehlt.
* Hybrid-, Setup/Ring-Out- und Protect-Modus; Restore nur nach Machbarkeit.
* Windows-Build, AAX/CLAP-Analyse.
* Fine-Tuning von ResonanceNet-S auf echten Raum-/Gesangsaufnahmen.
* Sichtprüfung des neuen Manager-Panels (kein Display in der VM).

## Nächster konkreter Schritt

Raumprofile sind als CSV-Dateien über EXP/IMP nutzbar (Dateiname = Profilname).
Pluginval 5–10 und auval sind in der macOS-CI grün. Als Nächstes folgen ein
Profilbrowser und die Sichtprüfung des GUI bei 100/150/200 % Skalierung. Die Phase-3-Datenmodelle sind ohne macOS testbar und jetzt
durch 224 Checks abgedeckt.

## Build und Test

```
# DSP-Tests (Linux, ohne JUCE)
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic -I Source -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp -o /tmp/defb_tests && /tmp/defb_tests

# Vollbau (macOS)
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
```

## Arbeitsbranch

`freebuff/181bf6091d3b11a2c6422f0b`, Push auf `main` über den Rolling-Release.
