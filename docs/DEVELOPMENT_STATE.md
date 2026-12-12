# Entwicklungsstand

Stand: 2026-12-12. Nächster Schritt steht am Ende.

## Phase

Phase 1 (Grundlagen und Fehlerbehebung) abgeschlossen. Phase 2 (DSP
Professional) teilweise: Music Guard, Prädiktion, Filterqualität,
Kanalverarbeitung. Phase 6–10 (Modell, Training, Export, C++-Integration)
für ResonanceNet-S abgeschlossen. Phase 3 (Filter Manager, History, Profile)
und die restlichen UI-/Plattformpunkte sind offen.

## Abgeschlossen und verifiziert

* Repository-Audit (`docs/PRODUCTION_AUDIT.md`).
* Testbasis: 136 Checks, 0 Fehler (Befehl in `docs/TEST_REPORT.md`).
* ResonanceNet-S trainiert (104 609 Parameter), in C++ eingebettet und gegen
  PyTorch geprüft (max. Abweichung 1,8e-7). Hold-out: Band-F1 0,865,
  Clip-FPR 0,021. Ablation im DSP-Pfad: F1 1,00, FPR 0,00.
* 18 Werkspresets statt fünf.
* G13 behoben, Regression im Korpus.
* Analyse je Kanal, Warm-up, Stabilitätstore, KI nur als Zusatz.
* Modi `Analyze` und `Manual` in Engine, Parameterliste und Oberfläche.
* JUCE-Übersetzungseinheiten mit `-fsyntax-only` geprüft.

## Offen (Auszug)

* pluginval Stufe 8/10, Sanitizer, GUI-/Accessibility-Tests: brauchen macOS.
* Filter Manager als Tabelle, Feedback History mit CSV/JSON-Export.
* Raumprofile (Speichern/Laden/Export) und Filter-Manager-Tabelle.
* Feedback History mit CSV/JSON.
* Hybrid-, Setup/Ring-Out- und Protect-Modus; Restore nur nach Machbarkeit.
* Windows-Build, AAX/CLAP-Analyse.
* Fine-Tuning von ResonanceNet-S auf echten Raum-/Gesangsaufnahmen.

## Nächster konkreter Schritt

Filter Manager + Feedback History (Phase 3), danach Raumprofile.
Beides ist ohne macOS-Hardware testbar (Datenmodell + Engine-Anbindung).

## Build und Test

```
# DSP-Tests (Linux, ohne JUCE)
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp -o /tmp/defb_tests && /tmp/defb_tests

# Vollbau (macOS)
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
```

## Arbeitsbranch

`freebuff/181bf6091d3b11a2c6422f0b`, Push auf `main` über den Rolling-Release.
