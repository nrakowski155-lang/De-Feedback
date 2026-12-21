# Training Guide – De-Feedback Audio Models

Stand: 2026-12-21. Alle Befehle sind aus dem Repository-Wurzelverzeichnis
auszuführen. Die Pipeline nutzt **keine kostenpflichtigen Dienste**. Für
NoiseNet-S v2 wird LibriSpeech Mini (OpenSLR SLR31, CC BY 4.0) von OpenSLR
geladen; alle anderen Daten werden lokal erzeugt. Lizenzen und Attribution:
`DATASET_LICENSES.md`.

## 1. Umgebung

```bash
python3 -m venv .venv
source .venv/bin/activate
pip install -r training/requirements.txt
```

`training/requirements.txt` enthält numpy, torch, scipy, soundfile, pystoi
(kleines, MIT-lizenziertes STOI-Paket) und coremltools (nur für den optionalen
Core-ML-Export auf macOS). Für CPU-Wheels ohne CUDA:
`pip install --index-url https://download.pytorch.org/whl/cpu torch`.

In dieser Linux-VM gemessen: Python 3.12.3, NumPy 2.5.5, PyTorch 2.16.0+cpu,
scipy 1.18.1, soundfile 0.14.0, pystoi, 2 vCPUs, ~3,8 GB RAM.

* **CPU** ist der Standard und reproduzierbar. Beide kleinen Modelle laufen auf
  CPU schneller als ihr Trainingsaufwand rechtfertigt.
* **Apple Silicon (M3, 16 GB)**: `training/train.py` (großes Core-ML-Modell)
  nutzt MPS automatisch (`torch.backends.mps.is_available()`), sonst CPU.
  Die kleinen Modelle (`train_neural.py`, `train_noise.py`) laufen bewusst auf
  CPU. Der M3-Pfad ist in dieser VM **nicht gemessen**.
* **NVIDIA / Cloud**: die Skripte nutzen CUDA nicht automatisch. Für GPU-Läufe
  `torch.device("cuda")` in `train.py` setzen; die Datenmengen der kleinen
  Modelle sind klein.
* Batch-Größe, Epochen, Lernrate, Seed und Modellpfade sind Kommandozeilen-
  parameter. `torch.set_num_threads` begrenzt die CPU auf die verfügbaren Kerne.

## 2. Pipeline-Übersicht

```
training/prepare_speech.py  LibriSpeech Mini (CC BY 4.0) laden, MD5 prüfen, entpacken
training/noise_data.py      4-s-Patches: echte Sprache + synthetische Quellen/Räusche
training/noise_e2e_harness.cpp  exakter C++-Pfad (Engine + Netz B + NoiseSuppressor) als Datei
training/eval_noise_e2e.py  SI-SDR/STOI vor/nach auf gehaltenen echten Sprechern
training/synthesize.py      synthetische 9-s-Programme → 64×256-Patches (großes Modell)
training/train_neural.py    ResonanceNet-S (Netz A) → Source/ai/NeuralWeights.h
training/simulator.py       geschlossene akustische Rückkopplungsschleifen + Störgeräusche
training/train_noise.py     NoiseNet-S v2 (Netz B) → Source/ai/NoiseWeights.h
training/optimize_noise.py  Pruning-/INT8-Studie für NoiseNet-S v2
training/train.py           großes CNN+GRU (Core ML, ~1,21 Mio. Parameter), nicht trainiert
training/export_coreml.py   Core-ML-Export (macOS/coremltools)
training/benchmark_coreml.py Core-ML-Latenz (macOS)
```

Synthetische Daten werden vollständig im Repository erzeugt. Einzige externe
Daten sind die LibriSpeech-Mini-Archive für Sprache (siehe
`DATASET_LICENSES.md` mit Quellen-URLs, MD5-Prüfsummen und Attribution).

## 3. Closed-Loop-Simulator

`training/simulator.py` (numpy) rendert Live-Szenen mit **echter rekursiver
Rückkopplungsschleife** (partitionierte FFT-Faltung des Raumimpulsgangs):

* Räume: `small_stage`, `conference`, `club`, `concert_hall`, `church`,
  `open_air` mit RT60, Direktabstand, Verstärkungsbereich, Helligkeit
* Mikrofon-/Lautsprecher-Färbung, Bewegung (Kreuzblende zwischen zwei Pfaden)
* Störgeräusche: `white`, `pink`, `brown`, `hum`, `fan`, `aircon`, `wind`,
  `clicks`
* Programm: `speech_male/female`, `vocal` (Gesang mit Vibrato), `music`, `sine`

```bash
python3 training/simulator.py --scene list
python3 training/simulator.py --scene church --seconds 6 --program music \
    --noise pink --out /tmp/church.wav
python3 training/simulator.py --scene open_air --seconds 6 --gain 0.9 \
    --program speech --movement 0.8 --noise wind --out /tmp/openair.wav
```

Der Simulator ist in `train_noise.py` importiert; ein Szenenrender dauert in
der VM für 4 s etwa 0,4–1,1 s. Er ersetzt keine realen Aufnahmen, deckt aber
mehr Raum-/Pfadvarianten ab als handgebaute Beispiele.

## 4. Netz A – ResonanceNet-S trainieren

```bash
python3 training/train_neural.py --train 1500 --val 250 --test 400 --epochs 34
```

Erzeugt die Patches (Cache unter `training/dataset/cache/`, gitignored),
trainiert, schreibt Checkpoint, `neural_metrics.json`, Gewichte nach
`Source/ai/NeuralWeights.h` und Referenzvektoren nach
`tests/NeuralReference.h`. Details und Ergebnisse: `docs/NEURAL_MODEL.md`.
Hinweis: `train_neural.py` speichert den besten Modellzustand, unterstützt
aber noch **kein** nahtloses Fortsetzen eines unterbrochenen Laufs (offener
Punkt; `train_noise.py` kann es).

## 5. Netz B – NoiseNet-S v2 trainieren

```bash
# 1) Echte Sprache (einmalig, ~350 MB Archive, Prüfsummen in DATASET_LICENSES.md)
python3 training/prepare_speech.py --dest training/dataset/real/librispeech

# 2) Training: 6000 Patches aus zwei Seeds, 400 Val, 400 Test, max. 40 Epochen
python3 training/train_noise.py --train 6000 --val 400 --test 400 --epochs 40 \
    --seed 20261300 --train-seeds 20261301,20261311

# 3) Nur Export aus vorhandenem Checkpoint (z. B. nach Code-Änderung)
python3 training/train_noise.py --export-only --arch v2 --train 3000 \
    --train-seeds 20261301,20261311 --val 400 --test 400 --epochs 40 \
    --seed 20261300 --out training/checkpoints/noise_net_s.pt

# 4) Unterbrochenen Lauf fortsetzen (lädt Optimizer/Scheduler/Epoche/Patience)
python3 training/train_noise.py --resume
```

* **Daten** (`training/noise_data.py`): 4-s-Patches bei 48 kHz. Echte Sprache
  aus `train-clean-5` (28 Sprecher, 5,31 h); jedes Segment startet an einer
  zufälligen Stelle der aus den Äußerungen eines Sprechers zusammengesetzten
  Datei (mit 0,25-s-Pausen). Val/Test aus `dev-clean-2` (26 Sprecher, 2,04 h),
  nach Sprechern in disjunkte Folds geteilt (13/13, kein Sprecher in zwei
  Splits). Optional kurzer Raum (28 %) und hochfrequentes „Air“ (65 %).
  Synthetische Quellen: Sprache, Gesang, Musik, Sinus, Stille. Acht Rauschtypen;
  SNR −8…+28 dB und 28–42 dB; 14 % reine Rausch-Patches. Label je Band:
  gewolltes Signal > Rauschen + 1 dB und > −85 dB (Mittel über die letzten
  96 Frames = 0,51 s); Clip-Label: im letzten 1 s kein gewolltes Signal, wenn
  die Quelle Noise-Only ist oder Clean-RMS ≤ 0,25 × Noise-RMS.
* **Architektur v2:** 4 Eingangskanäle (Pegel, Δ8, Δ32, lokaler Kontrast ±4
  Bänder / 9), CNN 4→16→16 (k3), Squeeze-Excitation 16→8→16, Skip-Kopf je Band,
  kausaler GRU 32, Presence-/Clip-Kopf, 105 002 Parameter. Alternativen `small`
  und `v2heavy` sind nur für Ablationsläufe da.
* **Loss:** BCE mit Gewicht `1+3·y` für seltene Präsenzbänder plus gewichtete
  Clip-BCE. AdamW, Cosine Annealing, Gradient Clipping 1,0, Early Stopping
  (Patience 8). Danach Temperatur-Skalierung für Presence und Clip auf dem
  Validierungssplit; die Temperaturen werden in die exportierten Gewichte
  eingerechnet.
* **Export:** `Source/ai/NoiseWeights.h` (float32, constexpr) und
  `tests/NoiseReference.h` (drei Patches + PyTorch-Ausgaben, C++-Float-Literale).

Gemessener Lauf in dieser VM (Seed 20261300): 6000 Trainings-Patches (zwei
Seeds), 36 Epochen, bestes Val-Loss 0,4261 in Epoche 26, Trainingszeit 418,8 s.
Hold-out Mixed-Test 400 (247 echte Sprache): Precision 0,892, Recall 0,961,
F1 **0,925**, Brier 0,049, ECE 0,030, Noise-Only-Recall 0,972; Slice echte
Sprache F1 0,927. Synthetic-Test 400: F1 0,935. Legacy-Synthetic 200: F1 0,934.
Alte v1: Mixed F1 0,695 (echte Sprache 0,672), Legacy 0,798.

## 6. Optimierung (Pruning / Quantisierung)

```bash
python3 training/optimize_noise.py
```

Ergebnis in `training/checkpoints/noise_optimization.json` (Seed 20261300,
Mixed-Test 400):

| Variante | Größe | Precision | Recall | F1 |
| --- | --- | --- | --- | --- |
| float32 (ausgeliefert) | 0,426 MB | 0,892 | 0,961 | 0,925 |
| 20 % globales L1-Pruning | – | 0,887 | 0,961 | 0,923 |
| 40 % globales L1-Pruning | – | 0,901 | 0,948 | 0,924 |
| dynamisches INT8 (Linear+GRU) | 0,118 MB | 0,892 | 0,962 | 0,925 |

Entscheidung: float32 bleibt ausgeliefert. Pruning/INT8 ändern die Laufzeit
der C++-Inferenz nicht, solange kein komprimiertes C++-Format existiert. INT8
ist ein Kandidat für einen späteren Contract-Wechsel (72 % kleinere Datei,
F1 ±0,000).

## 7. End-to-End-Prüfung (Netz B + NoiseSuppressor)

```bash
g++ -O2 -std=c++20 -I Source -I Source/dsp -I Source/ai \
    training/noise_e2e_harness.cpp Source/dsp/DeFeedbackEngine.cpp \
    Source/dsp/NoiseSuppressor.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp Source/ai/NoiseMaskModel.cpp \
    -o /tmp/defb_noise_e2e
python3 training/eval_noise_e2e.py --clips 5 --reduction 12
```

Der Lauf nutzt 5 gehaltene Sprecher (`dev-clean-2`, Fold „odd“), 6,5-s-Clips,
8 dB SNR und synthetische Störgeräusche; ausgewertet wird ab 2 s (KI-Warm-up
~1,37 s). Ergebnisse (Speech/Vocals/Music): SI-SDR **+1,61 / +1,50 / +1,05 dB**,
STOI **−0,016 / −0,011 / −0,009**. Details, Einordnung und Grenzen in
`BENCHMARKS.md` §2. Kurz: SI-SDR gewinnt in jedem Clip, STOI verliert leicht;
in einer separaten Python-STFT-Simulation mit linearer Vollband-Absenkung
verliert auch eine Orakel-Bandmaske STOI (+2,42 dB / −0,035; kein C++-Wert).
Verständlichkeit braucht Hörtests.

## 8. Reproduzierbarkeit und Fortsetzen

* Seeds: `train_neural.py` 20261212, `train_noise.py` 20261300 (Trainings-Patches
  20261301 + 20261311, Val 20261302, Test 20261303), E2E 20261399.
* Checkpoints: `training/checkpoints/*.pt` mit Modell, Optimizer, Scheduler,
  Epoche, Patience, History (NoiseNet-S) bzw. Modell + Contract (ResonanceNet-S).
* Metriken: `training/checkpoints/*_metrics.json`, E2E in
  `noise_e2e_metrics.json`.
* Gewichte: `Source/ai/NeuralWeights.h`, `Source/ai/NoiseWeights.h`; Hashes in
  `MODEL_REGISTRY.md`.
* `training/dataset/`, `training/checkpoints/`, `training/export/` sind
  gitignored und werden aus den Skripten neu erzeugt.

## 9. Hardware-Grenzen und offene Punkte

* Keine Messung auf dem MacBook Air M3, kein Core ML, keine NVIDIA-GPU.
* Kein Training/Fine-Tuning auf echten Raum-, Gesangs-, Musik- oder
  Instrumentenaufnahmen; LibriSpeech sind trockene Lesesprache-Aufnahmen.
  Reale Störgeräusche (Lüfter, Klimaanlage, Raum) fehlen im Training.
* Großes Core-ML-Modell (`training/model.py`, 1 210 513 Parameter) ist nur als
  Konstruktion/Exportpfad vorhanden und **nicht trainiert**.
* Ein gemeinsamer Trainings-Orchestrator (Konfigurationsdatei, automatischer
  Architekturvergleich über mehrere Läufe) fehlt noch; die Einzelskripte sind
  deterministisch und per CLI parametrierbar.
