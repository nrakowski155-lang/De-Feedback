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
| ID / Version | `noise-net-s` / v1 |
| Datei | `Source/ai/NoiseWeights.h` (inline constexpr float32) |
| SHA-256 | `f2b94e0142b76177c71066131f88ff37bd1fe3d9a9c4ad77b242ec4fb25b7d36` |
| Parameter | 104 609 |
| Architektur | Causal CNN 2→16→16 über Bänder, GRU 32, Presence- und Noise-Clip-Kopf |
| Eingang / Ausgang | Patch 64×256 → Presence [64], Noise-Clip [1] |
| Training | `training/train_noise.py`, Seed 20261220, 24 Epochen, synthetisch; Checkpoint `training/checkpoints/noise_net_s.pt` (gitignored), SHA-256 `b654bb2f…` |
| Metriken | Hold-out 200 Patches: P 0,682 / R 0,962 / F1 0,798, Noise-Only-Recall 0,974 |
| Integration | `Source/ai/NoiseMaskModel.cpp` → `Source/dsp/NoiseSuppressor.cpp` → `defb::Engine`; Worker-Thread; 2047 Samples Latenz, wenn die Stufe in Hunt/Dynamic läuft (0 Samples in Bypass, Analyze, Manual, Off) |
| Status | **aktiv (Opt-in)**, Standard `noiseReduction = 0` = Bypass; 8 von 18 Werkspresets aktivieren es; Editor: Regler DENOISE + Tasten SPEECH/VOCALS/MUSIC; geprüft in `tests/noise_test.cpp` (33 Checks, C++ = PyTorch 2,38e-7) und `tests/state_test.cpp` (Latenz-Sync, Presets) |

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

### Komprimierte NoiseNet-S-Varianten

| Variante | Status | Grund |
| --- | --- | --- |
| 20 % / 40 % L1-Pruning | gemessen, nicht ausgeliefert | F1 0,813/0,814 auf kleinem synthetischem Hold-out; kein C++-Laufzeitvorteil ohne Formatwechsel |
| dynamisches INT8 | gemessen, nicht ausgeliefert | 0,115 MB, F1 0,797; C++-Inferenz ist float32 |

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

Alle Gewichte stammen aus eigenen Trainingsläufen auf synthetischen,
repo-internen Daten. Keine Drittgewichte, keine fremden Audiodateien.
Siehe `DATASET_LICENSES.md` und `TRAINING_GUIDE.md`.
