# Entwicklungsstand

Stand: 2026-12-21. Nächster Schritt steht am Ende.

## Phase

Phase 1 (Grundlagen und Fehlerbehebung) abgeschlossen. Phase 2 (DSP
Professional) teilweise: Music Guard, Prädiktion, Filterqualität,
Kanalverarbeitung. Phase 6–10 (Modell, Training, Export, C++-Integration)
für ResonanceNet-S abgeschlossen. Phase 3 ist für Filter Manager und Feedback
History und Raumprofile als CSV umgesetzt; die Plattformpunkte bleiben offen.

## Abgeschlossen und verifiziert

* Repository-Audit (`docs/PRODUCTION_AUDIT.md`).
* Testbasis: 224 DSP-Checks, 33 Noise-Checks und 73 State-Checks (28 Codec +
  45 AudioProcessor), **330 Checks, 0 Fehler** (Befehle in
  `docs/TEST_REPORT.md`).
* **Network B (NoiseNet-S + NoiseSuppressor):** NoiseNet-S (104 609 Parameter)
  und hybrider NoiseSuppressor mit Stimmschutz-Kurve (Schwellen Speech 0,85 /
  Vocals 0,50 / Music 0,25), klassischem Fallback, 2047 Samples Latenz nur in
  Hunt/Dynamic; Editor mit DENOISE-Regler, SPEECH/VOCALS/MUSIC-Tasten und
  Statuszeile; 8 von 18 Werkspresets aktivieren Netz B; Latenzmeldung wird
  zur Laufzeit synchronisiert: `processBlock()` veröffentlicht sie nur
  lock-free, ein 25-ms-Timer auf dem Message-Thread ruft `setLatencySamples()`
  bei Änderung. Die macOS-CI führt jetzt auch `defb_noise_tests` aus.
* JUCE-8.0.9-Build in der Linux-VM: `defb_state_tests` kompiliert und linkt
  `PluginProcessor.cpp` und `PluginEditor.cpp`; Editor offscreen bei 840×580
  und 672×464 gerendert und gesichtet (kein nativer macOS-Test).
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
* Host-State-Roundtrip: Das CMake-Ziel `defb_state_tests` läuft mit 73 Checks
  (28 Codec + 45 AudioProcessor: Parameter inkl. Noise, Presets, Notches,
  Latenz-Sync 0 ↔ 2047, `processBlock` ohne Allokation) lokal in der Linux-VM
  mit JUCE 8.0.9 und in der macOS-CI.

## Offen (Auszug)

* Sanitizer, nativer macOS-GUI-/Accessibility-Test, Logic-/AU-Test und der
  Hörtest (echte Stimme, Raum, Noise-Reduction) stehen aus: brauchen macOS
  bzw. echte Aufnahmen. Netz B ist rein synthetisch trainiert.
* Raumprofile: CSV-Export/Import im Manager vorhanden; ein Profilbrowser mit Namen/Kategorien fehlt.
* Hybrid-, Setup/Ring-Out- und Protect-Modus; Restore nur nach Machbarkeit.
* Windows-Build, AAX/CLAP-Analyse.
* Fine-Tuning von ResonanceNet-S auf echten Raum-/Gesangsaufnahmen.
* „Rückkopplung vor der Hörbarkeit entfernen“ ist nur synthetisch belegt; ein
  zusätzlicher „approach“-Prädiktor wurde geprüft und verworfen.

## Nächster konkreter Schritt

Netz B ist im Editor und in den Presets bedienbar. Push auf `main` und
macOS-CI-Lauf (Build, `auval`, pluginval 5–10, PKG, Rolling-Release) stehen als
nächster Schritt an; danach folgen der Hörtest in Logic Pro und die native
macOS-Sichtprüfung bei 100/150/200 % Skalierung. Die Phase-3-Datenmodelle sind
durch 224 DSP- und 33 Noise-Checks abgedeckt.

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
