# Model Registry – De-Feedback

Stand: 2026-12-21. Diese Datei führt jedes Modell, das im Repository
existiert, mit Vertrag, Herkunft, Prüfstatus und Ersetzungsregel.

## Aktive Modelle (im Plugin ausgeliefert)

### ResonanceNet-S (Netz A – Feedback-Erkennung)

| Feld | Wert |
| --- | --- |
| ID / Version | `resonance-net-s` / v1 |
| Datei | `Source/ai/NeuralWeights.h` (inline constexpr float32) |
| SHA-256 | `e5b2aed9b101f924da6ac4b30540283776075d217cd64204a71fa8ba30085039` |
| Parameter | 104 609 |
| Architektur | Causal CNN 2→16→16 über Bänder, GRU 32, Masken- und Clip-Kopf |
| Eingang / Ausgang | Patch 64×256 → Bandmaske [64], Clip [1] |
| Training | `training/train_neural.py`, Seed 20261212, 34 Epochen, synthetisch |
| Metriken | Hold-out 400 Patches: Band-F1 0,865, Clip-FPR 0,021; C++-Ablation 32 Engine-Patches: F1 1,00/FPR 0,00 |
| Integration | `Source/ai/NeuralMaskModel.cpp`, Worker-Thread, 0 Samples Latenz |
| Status | **aktiv**, Standardmodell für Feedback; geprüft in `tests/dsp_test.cpp` |

### NoiseNet-S (Netz B – Rausch-/Präsenzerkennung)

| Feld | Wert |
| --- | --- |
| ID / Version | `noise-net-s` / **v2** |
| Datei | `Source/ai/NoiseWeights.h` (inline constexpr float32, 1 612 003 Bytes) |
| SHA-256 | `7d40a1971371cd26e11e82d0859af6c494ca0006c85d4cbb09cca4174e343216` |
| Parameter | **105 002** |
| Architektur | 4 Eingangskanäle (Pegel, Δ8, Δ32, lokaler Spektralkontrast ±4 Bänder / 9), CNN 4→16→16 (k3), Squeeze-Excitation 16→8→16, lokaler Skip-Kopf je Band, kausaler GRU 32 über 64 Frames, Presence- und Noise-Clip-Kopf |
| Eingang / Ausgang | Patch 64×256 → Presence [64], Noise-Clip [1] |
| Training | `training/train_noise.py`, Seed 20261300, 6000 gemischte Patches (Seeds 20261301/20261311), 36 Epochen, Early Stop (bestes Val-Loss 0,4261 in Epoche 26); Checkpoint `training/checkpoints/noise_net_s.pt` (gitignored), SHA-256 `d03c32fd3117a6405decfda51ff48d3a45e3402021e3305eb17380a9f50c2b41` |
| Temperatur | Presence T = 1,2785, Clip T = 1,5087 (auf Validierung), in die exportierten Gewichte eingerechnet |
| Daten | LibriSpeech Mini `train-clean-5`/`dev-clean-2` (CC BY 4.0, sprechersauber getrennt) + synthetische Sprache/Gesang/Musik + 8 Rauschtypen, SNR −8 … +28 dB und 28–42 dB, Raum-/Air-Augmentierung |
| Metriken Mixed-Test 400 (247 echte Sprache) | kalibriert: P 0,892 / R 0,961 / **F1 0,925**, Brier 0,049, ECE 0,030, Noise-Only-Recall 0,972, Noise-Only als Sprache 0,028; Slice echte Sprache F1 **0,927**, synthetisch F1 0,921 |
| Metriken Synthetic-Test 400 | P 0,916 / R 0,955 / **F1 0,935**, Brier 0,037, Noise-Only-Recall 1,000 |
| Metriken Legacy-Synthetic-Test 200 | P 0,915 / R 0,954 / **F1 0,934** |
| Baseline v1 auf Mixed-Test | P 0,720 / R 0,672 / F1 0,695 (echte Sprache 0,672); auf Synthetic 0,770; auf Legacy 0,798 |
| Integration | `Source/ai/NoiseMaskModel.cpp` → `Source/dsp/NoiseSuppressor.cpp` → `defb::Engine`; Worker-Thread; 2047 Samples Latenz wenn aktiviert |
| End-to-End (5 gehaltene Sprecher, 8 dB SNR, 12 dB, Steady-State) | Speech SI-SDR **+1,61 dB** / STOI −0,016; Vocals +1,50 dB / −0,011; Music +1,05 dB / −0,009; Details und Grenzen in `BENCHMARKS.md` |
| Inferenz | p95 rund 8,3 ms/Patch CPU-Zeit (20×20 Aufrufe, 2 vCPUs: 8,30–8,83 ms in vier Läufen, frühere Stichproben 7,99–8,35 ms); allocation-free |
| Status | **aktiv (Opt-in)**, Standard `noiseReduction = 0` = Bypass; geprüft in `tests/noise_test.cpp` (23 Checks, C++ = PyTorch 2,98e-7) |

## Nicht aktive / geplante Modelle

### ResonanceNet Balanced v1 (großes Core-ML-Modell)

| Feld | Wert |
| --- | --- |
| ID | `resonance-net-balanced-v1` |
| Definition | `training/model.py`, 1 210 513 Parameter (~2,4 MB FP16) |
| Pipeline | `synthesize.py` → `train.py` → `export_coreml.py` → `benchmark_coreml.py` |
| Status | **nicht trainiert**, nicht im Bundle, kein Core ML in dieser Umgebung |
| Bedingung für Aktivierung | Training auf M3/Core ML, p95 < 10 ms, Hold-out ≥ ResonanceNet-S |

### Kontextmodell (Netz C)

| Feld | Wert |
| --- | --- |
| ID | – |
| Status | **nicht implementiert** (siehe `AI_ARCHITECTURE.md` §4) |
| Bedingung | Nachweisbarer Vorteil gegenüber den vorhandenen DSP-/Band-Merkmalen auf realen Hold-out-Daten |

### Komprimierte NoiseNet-S-v2-Varianten

| Variante | Status | Grund |
| --- | --- | --- |
| 20 % / 40 % L1-Pruning | gemessen, nicht ausgeliefert | F1 0,923 / 0,924 auf Mixed-Test (Baseline 0,925); kein C++-Laufzeitvorteil ohne Formatwechsel |
| dynamisches INT8 | gemessen, nicht ausgeliefert | 0,118 MB, F1 0,925; C++-Inferenz ist float32 |

### Verworfene Varianten

| Variante | Status | Grund |
| --- | --- | --- |
| NoiseNet-S v2 heavy (dilatierte Depthwise-Conv) | Pilot, verworfen | Mixed-F1 0,872 gegen 0,887 der leichten v2 im 12-Epochen-Pilot, langsamer |
| NoiseNet-S small (2 Eingangskanäle, ohne SE/Skip) | Pilot, verworfen | Mixed-F1 0,861 gegen 0,887 im selben Pilot |

## Ersetzungsregel

Ein neues Modell ersetzt ein produktives nur, wenn **alle** Bedingungen
erfüllt sind:

1. Gleicher oder dokumentiert veränderter Tensor-Vertrag (`AiTypes.h`,
   `NoiseMaskModel.h`), Export reproduzierbar aus einem Skript im Repository.
2. C++-Inferenz stimmt mit PyTorch überein (max. Abweichung < 5e-4) und ist
   im Test ohne Allokation.
3. Metriken auf einem **getrennten** Hold-out verbessern den bisherigen
   Stand (F1, Recall, FPR) ohne Rückschritt bei Musik-/Sprachschutz.
4. Inferenzbudget: CPU-Zeit < 10 ms/Patch auf 2 vCPUs (Ziel; M3-Messung folgt).
5. Alle automatisierten Tests sind grün; neue Gewichte haben dokumentierten
   SHA-256 und eine Zeile in dieser Registry.
6. Kein unkontrolliertes Nachtraining im Live-Betrieb; Austausch nur über ein
   neues Plugin-Release.

## Herkunft und Lizenzen

* **ResonanceNet-S**: eigene Gewichte, ausschließlich auf synthetischen,
  repo-internen Daten trainiert.
* **NoiseNet-S v2**: eigene Gewichte, trainiert auf synthetischen, repo-internen
  Daten **und** LibriSpeech Mini (OpenSLR SLR31, CC BY 4.0, kommerziell
  nutzbar mit Attribution). Die verwendeten Archive, Prüfsummen, Split-Regeln
  und die Attribution stehen in `DATASET_LICENSES.md`. Es gibt keine
  Drittgewichte.
