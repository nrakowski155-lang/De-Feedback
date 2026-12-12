# Entwicklungsstand

Stand: 2026-12-12. Nächster Schritt steht am Ende.

## Phase

Phase 1 (Grundlagen und Fehlerbehebung) abgeschlossen. Phase 2 (DSP
Professional) teilweise: Music Guard, Prädiktion, Filterqualität,
Kanalverarbeitung. Phase 3–7 offen (siehe Checkliste).

## Abgeschlossen und verifiziert

* Repository-Audit (`docs/PRODUCTION_AUDIT.md`).
* Testbasis: 121 Checks, 0 Fehler (Befehl in `docs/TEST_REPORT.md`).
* G13 behoben, Regression im Korpus.
* Analyse je Kanal, Warm-up, Stabilitätstore, KI nur als Zusatz.
* Modi `Analyze` und `Manual` in Engine, Parameterliste und Oberfläche.
* JUCE-Übersetzungseinheiten mit `-fsyntax-only` geprüft.

## Offen (Auszug)

* pluginval Stufe 8/10, Sanitizer, GUI-/Accessibility-Tests: brauchen macOS.
* Filter Manager als Tabelle, Feedback History mit CSV/JSON-Export.
* Presets/Raumprofile über die vorhandenen sechs Presets hinaus.
* Hybrid-, Setup/Ring-Out- und Protect-Modus; Restore nur nach Machbarkeit.
* Windows-Build, AAX/CLAP-Analyse.
* Reales Modell (braucht Raumaufnahmen).

## Nächster konkreter Schritt

Filter Manager + Feedback History (Phase 3), danach Presets und Raumprofile.
Beides ist ohne macOS-Hardware testbar (Datenmodell + Engine-Anbindung).

## Build und Test

```
# DSP-Tests (Linux, ohne JUCE)
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic -I Source/dsp -I Source/ai \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    -o /tmp/defb_tests && /tmp/defb_tests

# Vollbau (macOS)
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
```

## Arbeitsbranch

`freebuff/181bf6091d3b11a2c6422f0b`, Push auf `main` über den Rolling-Release.
