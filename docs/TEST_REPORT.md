# Test Report

Stand: 2026-12-21 (Linux-VM, 2 vCPUs, ohne macOS/Xcode).

## Befehle

Rahmenfrei (DSP + Noise, g++, C++20):

```
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic -I Source -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/dsp/NoiseSuppressor.cpp \
    Source/ai/MaskModel.cpp Source/ai/NeuralMaskModel.cpp Source/ai/NoiseMaskModel.cpp \
    -o /tmp/defb_tests && /tmp/defb_tests
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic -I Source -I Source/dsp -I Source/ai -I tests \
    tests/noise_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/dsp/NoiseSuppressor.cpp \
    Source/ai/MaskModel.cpp Source/ai/NeuralMaskModel.cpp Source/ai/NoiseMaskModel.cpp \
    -o /tmp/defb_noise_tests && /tmp/defb_noise_tests
```

State- und Processor-Tests mit JUCE 8.0.9 (CMake-Ziel `defb_state_tests`):
JUCE 8.0.9 geklont, mit CMake/Ninja gebaut und die fehlenden Header/Libs für
X11-Kern, FreeType, Fontconfig und zlib aus Ubuntu-Paketen extrahiert
(ALSA=0, X11-Extras=0). Die macOS-CI baut dasselbe Ziel mit Xcode.

## Ergebnis (2026-12-21, Linux-VM)

| Bereich | Checks | Ergebnis |
| --- | --- | --- |
| DSP/ResonanceAI (`tests/dsp_test.cpp`) | 224 | **0 Fehler** |
| Netz B / NoiseSuppressor (`tests/noise_test.cpp`) | 33 | **0 Fehler** |
| State-Tests (`tests/state_test.cpp`) | 73 | **0 Fehler** (28 Codec + 45 AudioProcessor) |
| Summe lokal ausgeführt | **330** | **0 Fehler** |

### DSP-Korpus (unverändert, 224 Checks)

Enthalten sind unter anderem:

* Erkennung: 90 Hz bis 15 kHz, 44,1/48/96/192 kHz, Blöcke 1–2048, Stille,
  NaN/Inf, gegenphasiges Stereo.
* Geschlossener Kreis: ohne Plugin 0,252, mit Plugin 0,000; erste Reaktion
  **70 ms**; Spitze mit Plugin nicht höher als ohne (1,06 vs. 1,07).
* Negativer Korpus (synthetisch): Orgel, Gesang, Klavier, Streicher,
  Glissando, Pfeifton mit Vibrato, Raumresonanz, Programm-Anstieg, gehaltener
  Ton unter dem Programm, Stille, Rauschen → **0 Notches**.
* G13-Regression: Demo-Bett ohne Howls bei drei Pegeln → 0 Notches.
* Hochrate: Patch-Fenster 1,365 s und AI-FFT 2048/4096/8192; Ablation F1
  1,00 / FPR 0,00 auf 12 Patches je Rate.
* Feedback History, Filter-CSV-Roundtrip, Phantom-Release, Manager-Layout.
* Echtzeit-Allokation: `process()` ohne Allokation bei 44,1/48/96 kHz, Blöcken
  64–1024, manuellem Filter, State-Restore und aktivem Notch.

### Netz B / NoiseSuppressor (33 Checks)

* NoiseNet-S: C++-Inferenz = PyTorch (max. Presence-Diff und Clip-Diff unter
  5e-4), Inferenzbudget p95 unter 10 ms CPU-Zeit, nullptr-Fall.
* Rekonstruktion: Einheitsgain verzögert exakt (max. Fehler 1,19e-7, Latenz
  2047 Samples = 42,65 ms bei 48 kHz); Bypass 0 Samples.
* Daempfung: Presence 0 → −11,99 dB bei 12 dB Sollwert; Musik-Modus schützt
  Bänder mit Quellsignal (0,00 dB); klassischer Fallback ohne KI-Maske
  unterdrückt stationäres Rauschen (−10,3 dB nach 6 s).
* **Stimmschutz:** Presence 0,9 im Stimmband (300–3300 Hz) → **0,00 dB** bei
  1 kHz; gleichzeitig werden schmalbandige Rauschlinien bei 7,5 kHz und
  12 kHz (Presence 0) um je **−12,00 dB** abgesenkt (vorher −9,0 / −6,0 dB,
  weil das Band-Gate die Nachbarbänder der Linie stumm schaltete; jetzt nutzt
  das Gate den lautesten Bin des Frames). Speech Presence 0,5 → −2,03 dB;
  Vocals Presence 0,5 → 0,00 dB; Vocals Presence 0,1 → −6,14 dB.
* Engine-Integration: Dämpfung −27,9 dB mit frischer KI-Maske; 0 Allokationen
  im Audio-Thread; Analyze bleibt mit aktivem Netz B bit-exakt.
* Latenz-API: Hunt/Dynamic mit 12 dB → Stufe aktiv, 2047 Samples (42,65 ms);
  Analyze, Manual und 0 dB → inaktiv, 0 Samples.
* Reaktivierung: Hunt → Analyze → Hunt liefert kein altes Audio (max. Pegel
  nach Reaktivierung 0,00e+00).

### AudioProcessor-Tests (45 Checks + 28 Codec-Checks)

* State-Roundtrip: Parameter (inkl. `noiseReduction`/`noiseMode`), Preset-Index,
  feste Filter; zweiter Speichervorgang byte-identisch.
* Latenz-Synchronisation: Vollband-Preset (6 dB Music) meldet 2047 Samples,
  Live-Vocal-Preset (0 dB) 0 Samples; Podcast Studio (18 dB Speech) 2047;
  Analyze/Manual 0; Hunt 2047; 0 dB 0; 9 dB Vocals 2047. Nach dem Roundtrip
  wieder 2047 Samples. Der Audio-Callback veröffentlicht die Latenz nur
  lock-free (`pendingLatency`); der 25-ms-Timer auf dem Message-Thread setzt
  `setLatencySamples()` (im Test über `Timer::callPendingTimersSynchronously` in
  einer Warteschleife bis ~1 s, weil der JUCE-Timer-Thread asynchron startet;
  CI-Lauf 47 auf macOS scheiterte an der ersten 35-ms-Annahme).
* Gültige Werte: `noiseReduction` 0–24 dB in 1-dB-Schritten, `noiseMode` 0–2,
  Default 0 dB/Speech.
* Alle 18 Werkspresets: Latenz passt zu Modus und Noise-Einstellung, Werte in
  den gültigen Bereichen; genau 8 Presets aktivieren die Noise Reduction.
* `processBlock` mit aktivem NoiseSuppressor: 0 Allokationen (Positivkontrolle
  des Wächters vorhanden).
* Fremde/unlesbare Host-Zustände bleiben wirkungslos.

### GUI (Offscreen-Render, Linux-VM)

Der Editor wurde mit JUCE 8.0.9 offscreen gerendert und gesichtet (DejaVu als
Schrift, 840×580 und 672×464):

* 7 Hauptregler mit kompakten Werten (10.0, 12, 16, 24, 100, 4.0s, 18), LOW 80,
  HIGH 14.0k, Label DENOISE.
* Untere Reihe: MUSIC GUARD, AI, AUTO Q, SPEECH, VOCALS, MUSIC, LOCK, CLEAR –
  ohne Überlappung, auch bei Mindestgröße 672×464.
* Statuszeile über dem Footer: „1 NOTCH · 440 Hz · NEURAL 0% · DENOISE 18 dB
  SPEECH +42.6 ms · -0.7 dB NN“ (Dynamic, Live-Absenkung mit NN/DSP-Kennung)
  bzw. „LISTENING · DBL-CLICK ADDS A FILTER · NEURAL 0% · DENOISE 18 dB
  SPEECH STANDBY“ (Analyze).
* Untertitel „ADAPTIVE FEEDBACK SUPPRESSOR · RESONANCE AI · NOISE AI“ mit
  korrektem Mittelpunkt; zuvor zeigten Regler Rohwerte wie „24.0000038“ und
  der Untertitel „Â·“ (beides behoben).

Das ist kein nativer macOS-/Logic-GUI-Test; Schriftdarstellung, Skalierung und
Accessibility auf macOS stehen aus.

## Nicht ausgeführt (Blocker)

* macOS-CI (universeller AU/VST3-Build, DSP-/Noise-/State-Tests, `auval`,
  pluginval Stufen 5–10, PKG, Rolling-Release) – läuft auf GitHub Actions,
  nicht in dieser VM. Der Workflow führt seit dieser Sitzung auch
  `defb_noise_tests` aus (Schritt „Run noise tests“).
* Logic Pro / echtes AU-Laden, Monitorbetrieb, echter Hörtest mit Stimme und
  Raum: keine Hardware, kein macOS, keine lizenzierten Aufnahmen.
* Native macOS-Darstellung des Editors, Accessibility- und Skalierungstest.
* Sanitizer-Läufe (ASan/UBSan/TSan), 24-Stunden-Lauf, 32 Instanzen.
* M3/Core-ML-Inferenz (nur 2 vCPUs hier; Neuronales Netz p95 8,30 ms/Patch,
  NoiseNet-S 8,37 ms/Patch).
* „Rückkopplung vor der Hörbarkeit entfernen“ ist mit synthetischen Messungen
  belegt, nicht mit einem Hörtest. Ein zusätzlicher „approach“-Vorhersagezweig
  wurde geprüft und verworfen (Dips auf gehaltenem Akkord); die bestehende
  Onset-/Fast-Lane-/proaktive Spur bleibt unverändert.

Diese Punkte sind in `docs/RELEASE_READINESS.md` als Blocker geführt.
