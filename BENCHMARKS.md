# Benchmarks – De-Feedback

Stand: 2026-12-21. Alle neuen Messungen wurden in der Linux-VM ausgeführt
(g++ 13.3, `-O2`, 2 vCPUs, 3 GB RAM, 48 kHz Stereo, sofern nicht anders
angegeben). Werte aus früheren Läufen sind als solche gekennzeichnet. Zielwerte
sind als **Ziel** markiert; nicht gemessene Punkte stehen ausdrücklich unten.

## 1. Netzwerke

| Modell | Parameter | Größe (float32) | Inferenz | Quelle |
| --- | --- | --- | --- | --- |
| ResonanceNet-S (Netz A, ausgeliefert) | 104 609 | ~0,42 MB | 8,30 ms/Patch (Wanduhr, früherer Lauf, 2 vCPUs); Testbudget CPU-Zeit < 10 ms | `docs/NEURAL_MODEL.md` |
| NoiseNet-S v2 (Netz B, ausgeliefert) | **105 002** | 0,420 MB (0,426 MB State-Dict) | **p95 rund 8,3 ms/Patch** CPU-Zeit (20×20 Aufrufe, 2 vCPUs: 8,30–8,83 ms in vier Läufen, frühere Stichproben 7,99–8,35 ms; Wanduhr nicht separat) | `tests/noise_test.cpp`, 2026-12-21 |
| Großes Core ML CNN+GRU | 1 210 513 | ~2,4 MB FP16 | nicht gemessen (nicht trainiert) | `training/model.py` |

### NoiseNet-S v2 – Hold-out

Geteilte Testmengen, nie im Training; Patches 4 s, 400 gemischte Patches
davon 247 mit echter LibriSpeech-Sprache, 87 synthetische Quellen, 66 reine
Rausch-Patches. Metriken nach Temperatur-Kalibrierung (T Presence 1,2785,
Clip 1,5087):

| Metrik | v2 Mixed (400) | davon echte Sprache (247) | v2 Synthetic (400) | v2 Legacy-Synthetic (200) |
| --- | --- | --- | --- | --- |
| Band-Precision | 0,892 | 0,892 | 0,916 | 0,915 |
| Band-Recall | 0,961 | 0,965 | 0,955 | 0,954 |
| Band-F1 | **0,925** | **0,927** | **0,935** | **0,934** |
| Brier | 0,049 | 0,060 | 0,037 | 0,040 |
| ECE | 0,030 | – | 0,020 | 0,016 |
| Noise-Only-Recall | 0,972 | 0,800 (5 Patches) | 1,000 | 0,947 |
| Noise-Only als Sprache | 0,028 | 0,200 (1/5) | 0,000 | 0,053 |

Vergleich auf denselben neuen Testmengen:

| Modell | Mixed F1 | Echte Sprache F1 | Synthetic F1 | Legacy F1 |
| --- | --- | --- | --- | --- |
| NoiseNet-S **v2** (ausgeliefert) | **0,925** | **0,927** | **0,935** | **0,934** |
| NoiseNet-S v1 (alt, `noise_net_s_v1_legacy.pt`) | 0,695 | 0,672 | 0,770 | 0,798 |
| Klassische Basis (Pegel vs. 15-%-Perzentil) | 0,489 | – | 0,372 | 0,393 |

Die Mixed-Menge enthält 14 % reine Rausch-Patches, SNR −8…+28 dB und
28–42 dB, 28 % kurzer Raum, 65 % hochfrequentes „Air“; alle Metriken gelten
für diese Verteilung, nicht für reale Bühnen. Die Legacy-Menge ist der frühere
rein synthetische Hold-out; v1 erreichte dort 0,798, v2 0,934.

### C++ gegen PyTorch

| Modell | max. Abweichung | Test |
| --- | --- | --- |
| ResonanceNet-S | 1,79e-7 | `tests/dsp_test.cpp` |
| NoiseNet-S v2 | **2,98e-7** (Presence), 3,73e-9 (Clip), Referenz-Picks 21/179/11 | `tests/noise_test.cpp` |

### Kompression (NoiseNet-S v2, Mixed-Test 400)

| Variante | Größe | F1 | Entscheidung |
| --- | --- | --- | --- |
| float32 | 0,426 MB | 0,925 | ausgeliefert |
| 20 % / 40 % L1-Pruning | – | 0,923 / 0,924 | nicht ausgeliefert (kein Laufzeitgewinn im C++-Format) |
| dynamisches INT8 | 0,118 MB | 0,925 | Kandidat für späteren Export |

## 2. NoiseSuppressor (Netz-B-DSP-Stufe)

| Messgröße | Wert |
| --- | --- |
| Zusätzliche Latenz (aktiv, 48 kHz) | **2047 Samples = 42,65 ms** |
| Latenz 96 kHz / 192 kHz | 21,32 ms / 10,66 ms |
| Latenz (Bypass, `reductionDb = 0`) | 0 Samples |
| Rekonstruktion bei 0 dB Gain | max. Fehler 1,19e-7 |
| Absenkung bei Präsenz 0 und Soll 12 dB, 1 kHz | **−2,40 dB** (Tiefton-Schutz 20 % unter 1,5 kHz) |
| Absenkung bei Präsenz 0 und Soll 12 dB, 2 kHz | **−11,74 dB** |
| Musik-Modus bei Präsenz 0,30 | 0,00 dB (Band unangetastet) |
| Klassischer Fallback (keine KI-Maske), stationäres Rauschen | **−9,3 dB** nach 6 s |
| Durchsatz 48 kHz Stereo | **53,4× Echtzeit** (0,187 s für 10 s; früherer Lauf vor der Gain-Neuregel) |
| Durchsatz 96 kHz Stereo | **26,3× Echtzeit** (0,381 s für 10 s; früherer Lauf) |
| Engine inkl. Feedback-DSP + Noise, 48 kHz Stereo, 1 Notch | **20,4× Echtzeit** (0,491 s für 10 s; früherer Lauf) |
| Allokationen im Audio-Thread | 0 |

### End-to-End auf gehaltenen echten Sprechern

`training/eval_noise_e2e.py` + `training/noise_e2e_harness.cpp`: 5 Clips à
6,5 s von 5 gehaltenen Sprechern (`dev-clean-2`, Fold „odd“), 8 dB SNR,
synthetische Störgeräusche (white, pink, fan, hum, aircon), 12 dB Sollwert,
Auswertung ab Sekunde 2 (KI-Patch-Warm-up ~1,37 s). Exakter C++-Pfad
(Engine inkl. Feedback-DSP, NoiseNet-S v2, NoiseSuppressor).

| Modus | SI-SDR rein → raus | Δ SI-SDR | STOI rein → raus | Δ STOI |
| --- | --- | --- | --- | --- |
| Speech | +7,96 → +9,57 dB | **+1,61 dB** | 0,903 → 0,887 | −0,016 |
| Vocals | +7,96 → +9,46 dB | **+1,50 dB** | 0,903 → 0,891 | −0,011 |
| Music | +7,96 → +9,01 dB | **+1,05 dB** | 0,903 → 0,894 | −0,009 |

Speech pro Clip (Δ SI-SDR / Δ STOI): white +5,93 dB / −0,015; pink +1,04 dB /
−0,019; fan +0,08 dB / −0,020; hum +0,41 dB / −0,010; aircon +0,62 dB /
−0,014. Jeder Clip gewinnt SI-SDR, jeder verliert leicht STOI. Bypass
(`reductionDb = 0`): max |out − in| = 2,93e-8, 0 Samples Latenz.

Einordnung, ohne Schönfärbung:

* Die erste Fassung (lineare Absenkung über alle Bänder, Zeitglättung
  0,30/0,055, volles 6,5-s-Fenster inkl. Warm-up) erreichte Speech +0,21 dB /
  STOI −0,030. Eine Zwischenregel (S-Kurve 0,05–0,40, Zeitglättung 0,25/0,045,
  Steady-State) lag bei +0,27 dB / −0,035. Die neue Regel (Tiefton-Schutz,
  schnelle Glättung 1,0/0,5) verbessert beides deutlich.
* Die STOI-Abnahme ist kein Modellfehler: In einer **separaten Python-STFT-
  Simulation** mit linearer Vollband-Absenkung (nicht der C++-Harness, kein
  Tiefton-Schutz) erreichte eine Orakel-Bandmaske aus den wahren Band-Pegeln
  +2,42 dB / −0,035. STOI bestraft Band-Gain-Unterdrückung bei 8 dB SNR, weil
  sie auch schwache Sprachanteile in Rauschbändern absenkt. Für natürliche
  Sprache ist SI-SDR aussagekräftiger, für Verständlichkeit braucht es
  Hörtests.
* Im E2E-Lauf löste der Feedback-Detektor auf dem Hum-Clip 2 Notches aus
  (Sensitivität 24 dB, alle Modi). Das ist ein separater Fehlauslöser im
  Feedback-Pfad und nicht Teil dieser Runde.
* Es sind nur 5 Clips, ein Rauschpegel und synthetische Störgeräusche. Kein
  PESQ/POLQA, keine realen Raum-/Mikrofonaufnahmen, keine Hörtests.

## 3. Testsuite

| Suite | Checks | Ergebnis |
| --- | --- | --- |
| Bestehende DSP-/AI-Tests (`tests/dsp_test.cpp`) | 224 | **0 Fehler** (auch mit eingebundener Noise-Stufe) |
| Neue Netz-B-/NoiseSuppressor-Tests (`tests/noise_test.cpp`) | 23 | **0 Fehler** |
| Summe lokal ausgeführt | **247** | **0 Fehler** (Lauf 2026-12-21; p95 schwankt lastabhängig um 8,3 ms) |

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
* Reale Räume, reale Mikrofone, reale Aufnahmen, Hörtests; PESQ/POLQA.
* E2E mit mehr als 5 Clips, weiteren SNR-Werten, echtem Musik-/Gesangsmaterial
  und echten Störgeräuschen.
* Langzeitstabilität (24 h), 32 parallele Instanzen, Speicherverbrauch über Zeit.
* p95/p99 der NoiseSuppressor-Verarbeitungszeit über lange Läufe.
* GPU-Training (NVIDIA/Cloud) — nicht benötigt und nicht freigegeben.
