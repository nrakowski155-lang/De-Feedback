# Benchmarks – De-Feedback

Stand: 2026-12-21. Alle neuen Messungen wurden in der Linux-VM ausgeführt
(g++ 13.3, `-O2`, 2 vCPUs, 3 GB RAM, 48 kHz Stereo, sofern nicht anders
angegeben). Werte aus früheren Läufen sind als solche gekennzeichnet. Zielwerte
sind als **Ziel** markiert; nicht gemessene Punkte stehen ausdrücklich unten.

## 1. Netzwerke

| Modell | Parameter | Größe (float32) | Inferenz | Quelle |
| --- | --- | --- | --- | --- |
| ResonanceNet-S (Netz A, ausgeliefert) | 104 609 | ~0,42 MB | 8,30 ms/Patch (Wanduhr, früherer Lauf, 2 vCPUs); Testbudget CPU-Zeit < 10 ms | `docs/NEURAL_MODEL.md` |
| NoiseNet-S (Netz B, neu) | 104 609 | 0,423 MB | **p95 8,37 ms/Patch** CPU-Zeit (7×20 Aufrufe, 2 vCPUs; Wanduhr nicht separat) | `tests/noise_test.cpp`, 2026-12-21 |
| Großes Core ML CNN+GRU | 1 210 513 | ~2,4 MB FP16 | nicht gemessen (nicht trainiert) | `training/model.py` |

### NoiseNet-S Hold-out (200 synthetische Patches, Seed 20261223)

| Metrik | NoiseNet-S | Klassische Basis (Pegel vs. 15-%-Perzentil) |
| --- | --- | --- |
| Band-Precision | 0,682 | 1,000 |
| Band-Recall | 0,962 | 0,245 |
| Band-F1 | 0,798 | 0,393 |
| Noise-Only-Recall | 0,974 | 0,921 |
| Noise-Only als Sprache fehlklassifiziert | 0,026 | 0,079 |

Der hohe Recall ist für den Schutz von Sprache/Gesang wichtig; die Precision
begrenzt die Aggressivität der Absenkung. Alle Zahlen gelten für die
synthetische Verteilung, nicht für reale Bühnen.

### C++ gegen PyTorch

| Modell | max. Abweichung | Test |
| --- | --- | --- |
| ResonanceNet-S | 1,79e-7 | `tests/dsp_test.cpp` |
| NoiseNet-S | **2,38e-7** (Presence), 8,4e-9 (Clip) | `tests/noise_test.cpp` |

### Kompression (NoiseNet-S, gleicher Hold-out)

| Variante | Größe | F1 | Entscheidung |
| --- | --- | --- | --- |
| float32 | 0,423 MB | 0,798 | ausgeliefert |
| 20 % / 40 % L1-Pruning | – | 0,813 / 0,814 | nicht ausgeliefert (kein Laufzeitgewinn im C++-Format) |
| dynamisches INT8 | 0,115 MB | 0,797 | Kandidat für späteren Export |

## 2. NoiseSuppressor (Netz-B-DSP-Stufe)

| Messgröße | Wert |
| --- | --- |
| Zusätzliche Latenz (aktiv, 48 kHz) | **2047 Samples = 42,65 ms** |
| Latenz 96 kHz / 192 kHz | 21,32 ms / 10,66 ms |
| Latenz (Bypass, `reductionDb = 0`) | 0 Samples |
| Rekonstruktion bei 0 dB Gain | max. Fehler 1,19e-7 |
| Absenkung bei Präsenz 0, Soll 12 dB | **−11,99 dB** bei 1 kHz |
| Musik-Modus bei Präsenz 0,30 | 0,00 dB (Band unangetastet) |
| Klassischer Fallback (kein KI-Maske), stationäres Rauschen | **−11,2 dB** nach 6 s |
| Durchsatz 48 kHz Stereo | **53,4× Echtzeit** (0,187 s für 10 s) |
| Durchsatz 96 kHz Stereo | **26,3× Echtzeit** (0,381 s für 10 s) |
| Engine inkl. Feedback-DSP + Noise, 48 kHz Stereo, 1 Notch | **20,4× Echtzeit** (0,491 s für 10 s) |
| Allokationen im Audio-Thread | 0 |

Die 20,4× sind eine einzelne Wanduhr-Messung mit künstlichem Testsignal; der
frühere Referenzwert der Engine ohne Noise-Stufe lag bei 41,8× Echtzeit
(`docs/PERFORMANCE_REPORT.md`, anderer Korpus). Beide Werte zeigen ausreichend
Headroom, ersetzen aber keine Langzeit-/Mehrinstanzmessung.

### Stimmschutz (NoiseSuppressor, 12 dB, 48 kHz, Messung `tests/noise_test.cpp`)

| Modus / Presence | Gemessene Absenkung |
| --- | --- |
| Speech, Presence 0,9 (Stimmband 300–3300 Hz) | **0,00 dB** (unangetastet) |
| Speech, Presence 0,5 | −2,03 dB |
| Speech, Presence 0 | −12,00 dB (schmalbandige Rauschlinie 7,5 kHz und 12 kHz) |
| Vocals, Presence 0,5 | 0,00 dB |
| Vocals, Presence 0,1 | −6,14 dB |
| Music, Presence 0,3 | 0,00 dB |

## 3. Testsuite

| Suite | Checks | Ergebnis |
| --- | --- | --- |
| Bestehende DSP-/AI-Tests (`tests/dsp_test.cpp`) | 224 | **0 Fehler** (auch mit eingebundener Noise-Stufe) |
| Netz-B-/NoiseSuppressor-Tests (`tests/noise_test.cpp`) | 33 | **0 Fehler** (inkl. Stimmschutz, Latenz-API, Reaktivierung) |
| State-Tests (`tests/state_test.cpp`, JUCE 8.0.9, Linux-VM) | 73 | **0 Fehler** (28 Codec + 45 AudioProcessor) |
| Summe lokal ausgeführt | **330** | **0 Fehler** |
| GUI-Offscreen-Render (JUCE 8.0.9, 840×580 und 672×464) | – | gesichtet: 7 Hauptregler inkl. DENOISE, 3 Noise-Modus-Tasten, Statuszeile; keine Überlappung |

Build-Befehl (Linux, ohne JUCE):

```bash
g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic -I Source -I Source/dsp -I Source/ai -I tests \
    tests/noise_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/dsp/NoiseSuppressor.cpp \
    Source/ai/MaskModel.cpp Source/ai/NeuralMaskModel.cpp Source/ai/NoiseMaskModel.cpp \
    -o /tmp/defb_noise_tests && /tmp/defb_noise_tests
```

## 4. Simulator

| Szenario | Einstellungen | Renderzeit | Diagnose |
| --- | --- | --- | --- |
| `church`, 4 s, Musik, pink | Gain 0,85, RT60 3,12 s, Abstand 28,9 ms | 1,10 s | wachsende Raummoden (280 Hz … 10,4 kHz), RMS −10 dBFS |
| `open_air`, 4 s, Sprache | Gain 0,90, RT60 0,04 s, Abstand 20,4 ms | 0,44 s | wachsende Moden, Peak 0,37 |
| `small_stage`, 4 s, Gesang | Gain 0,70, Bewegung 0,8, Fan-Rauschen | 0,4 s (ähnlich) | wachsende Moden, Peak 0,69 |

Die Schleife ist rekursiv (partitionierte FFT-Faltung, RIR als FIR); es werden
keine Sinustöne auf einen Mix addiert. Die Diagnose „growing spectral peaks“ ist
nur ein Bericht, kein Trainingslabel.

## 5. Nicht gemessen / offen

* MacBook Air M3 (MPS/Core ML), Logic/AU, VST3-Validierung, GUI-Rendering.
* Reale Räume, reale Mikrofone, reale Aufnahmen, Hörtests.
* Langzeitstabilität (24 h), 32 parallele Instanzen, Speicherverbrauch über Zeit.
* p95/p99 der NoiseSuppressor-Verarbeitungszeit über lange Läufe.
* SI-SDR/STOI/PESQ auf echten Signalen (nur synthetischer Korpus vorhanden).
* GPU-Training (NVIDIA/Cloud) — nicht benötigt und nicht freigegeben.
