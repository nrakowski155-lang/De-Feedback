# Test Report

Ausgeführt am 2026-12-12 in der Linux-VM.

## Befehl

```
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic \
    -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp -o /tmp/defb_tests && /tmp/defb_tests
```

Zusätzlich: `-fsyntax-only` für `Source/PluginProcessor.cpp` und
`Source/PluginEditor.cpp` gegen JUCE 8.0.9 (fehlerfrei, mit den
`JucePlugin_*`-Defines aus `CMakeLists.txt`).

## Ergebnis

| Bereich | Checks | Ergebnis |
| --- | --- | --- |
| Gesamt | 136 | **0 Fehler** |
| ResonanceNet-S | 6 | C++-Inferenz = PyTorch (1,8e-7), 8,30 ms/Patch, Hold-out-Referenz |
| Ablation | 3 | Netz F1 1,00 / FPR 0,00, Heuristik F1 0,67 / FPR 1,00 (32 Engine-Patches) |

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
  Bandmaske und Clip-Kopf, Inferenzbudget, neuer Worker-Pfad ohne
  Fehlauslösung auf 8 s Musik.
* Ablation auf 32 echten Engine-Patches: 16 wachsende Resonanzen, 8 Musik,
  8 gehaltene harmonische Töne. Das Netz trennt sie (F1 1,00), die Heuristik
  markiert jede gehaltene Harmonische (FPR 1,00).

## Nicht ausgeführt (Blocker)

* pluginval (Stufe 5 in der CI, Stufe 8/10 angestrebt) — braucht macOS/Xcode.
* AU-Val, VST3-Validator, GUI-Renderingtest, Accessibility-Test — macOS.
* Sanitizer-Läufe (ASan/UBSan/TSan) — nicht in dieser CI-Stufe.
* Realer Hörtest, echte Raum-/Gesangsaufnahmen und ein Hold-out auf echten
  Bühnen — keine lizenzierten Aufnahmen und keine Hardware in der VM.
* M3-Inferenz p95 — nur 2 vCPUs hier; gemessen sind 8,30 ms/Patch.

Diese Punkte sind in `docs/RELEASE_READINESS.md` als Blocker geführt.
