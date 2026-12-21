# Training Guide – De-Feedback Audio Models

Stand: 2026-12-21. Alle Befehle sind aus dem Repository-Wurzelverzeichnis
auszuführen. Die Pipeline nutzt **keine kostenpflichtigen Dienste** und lädt
keine Audiodaten von Drittseiten.

## 1. Umgebung

```bash
python3 -m venv .venv
source .venv/bin/activate
pip install -r training/requirements.txt   # numpy, torch, coremltools
```

`coremltools` wird nur für den optionalen Core-ML-Export auf macOS gebraucht.
Unter Linux genügt `pip install numpy torch` (für CPU-Wheels ohne CUDA:
`pip install --index-url https://download.pytorch.org/whl/cpu torch`).

In dieser Linux-VM gemessen: Python 3.12.3, NumPy 2.5.5, PyTorch 2.16.0+cpu
(Installation mit `--index-url https://download.pytorch.org/whl/cpu`, weil die
Standard-Wheels CUDA-Bibliotheken mitbringen), 2 vCPUs, 3 GB RAM.

* **CPU** ist der Standard und reproduzierbar. Beide kleinen Modelle laufen auf
  CPU schneller als ihr Trainingsaufwand rechtfertigt.
* **Apple Silicon (M3, 16 GB)**: `training/train.py` (großes Core-ML-Modell)
  nutzt MPS automatisch (`torch.backends.mps.is_available()`), sonst CPU.
  Die kleinen Modelle (`train_neural.py`, `train_noise.py`) laufen bewusst auf
  CPU. Der M3-Pfad ist in dieser VM **nicht gemessen**.
* **NVIDIA / Cloud**: die Skripte nutzen CUDA nicht automatisch. Für GPU-Läufe
  `torch.device("cuda")` in `train.py` setzen oder die kleinen Skripte mit
  größerer Batch-Größe auf CPU laufen lassen; die Datenmengen sind klein.
* Batch-Größe, Epochen, Lernrate, Seed und Modellpfade sind Kommandozeilen-
  parameter. `torch.set_num_threads` begrenzt die CPU auf die verfügbaren Kerne.

## 2. Pipeline-Übersicht

```
training/synthesize.py      synthetische 9-s-Programme → 64×256-Patches (großes Modell)
training/train_neural.py    ResonanceNet-S (Netz A) → Source/ai/NeuralWeights.h
training/simulator.py       geschlossene akustische Rückkopplungsschleifen + Störgeräusche
training/train_noise.py     NoiseNet-S (Netz B) → Source/ai/NoiseWeights.h
training/optimize_noise.py  Pruning-/INT8-Studie für NoiseNet-S
training/train.py           großes CNN+GRU (Core ML, ~1,21 Mio. Parameter), nicht trainiert
training/export_coreml.py   Core-ML-Export (macOS/coremltools)
training/benchmark_coreml.py Core-ML-Latenz (macOS)
```

Alle Datensätze werden **vollständig im Repository erzeugt**. Es werden keine
fremden Audiodateien verwendet; die Lizenzlage ist damit eindeutig (siehe
`DATASET_LICENSES.md`).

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

## 5. Netz B – NoiseNet-S trainieren

```bash
# 600/120/200 Patches à 4 s, 24 Epochen, Export nach Source/ai/NoiseWeights.h
python3 training/train_noise.py --train 600 --val 120 --test 200 --epochs 24

# Unterbrochenen Lauf fortsetzen (lädt Optimizer/Scheduler/Epoche/Patience)
python3 training/train_noise.py --resume
```

* **Daten** (`build_split`): zufällige Mischung aus gewolltem Signal (Sprache,
  Gesang, Musik, Sinus, Stille) und Störgeräusch (8 Typen) bei SNR −5 … +25 dB
  bzw. reine Rausch-Patches. Label je Band: gewolltes Signal > Rauschen + 1 dB.
  Clip-Label: im letzten 1 s kein gewolltes Signal.
* **Split:** getrennte Seeds `seed+1/+2/+3`, kein Patch in zwei Splits. Die
  Szenen werden pro Patch neu synthetisiert; es gibt keine Wiederverwendung.
* **Loss:** BCE mit Gewicht `1+3·y` für seltene Präsenzbänder plus gewichtete
  Clip-BCE. AdamW, Cosine Annealing, Gradient Clipping 1,0, Early Stopping
  (Patience 6).
* **Export:** `Source/ai/NoiseWeights.h` (float32, constexpr) und
  `tests/NoiseReference.h` (drei Patches + PyTorch-Ausgaben).

Gemessener Lauf in dieser VM (Seed 20261220): Datenerzeugung 182,2 s (einmalig,
danach Cache), Training 40,0 s für 24 Epochen, 104 609 Parameter. Hold-out
(200 Patches, Seed 20261223): Precision 0,682, Recall 0,962, F1 0,798,
Noise-Only-Recall 0,974; klassische Basis: Precision 1,000, Recall 0,245,
F1 0,393. Der hohe Recall schützt Sprache/Gesang; die Precision begrenzt, wie
aggressiv das Modell absenken darf. Das ist ein **synthetischer** Hold-out.

## 6. Optimierung (Pruning / Quantisierung)

```bash
python3 training/optimize_noise.py
```

Ergebnis in `training/checkpoints/noise_optimization.json` (Seed 20261220):

| Variante | Größe | Precision | Recall | F1 |
| --- | --- | --- | --- | --- |
| float32 (ausgeliefert) | 0,423 MB | 0,682 | 0,962 | 0,798 |
| 20 % globales L1-Pruning | – | 0,712 | 0,948 | 0,813 |
| 40 % globales L1-Pruning | – | 0,717 | 0,943 | 0,814 |
| dynamisches INT8 (Linear+GRU) | 0,115 MB | 0,681 | 0,963 | 0,797 |

Entscheidung: float32 bleibt ausgeliefert. Pruning/INT8 ändern die Laufzeit
der C++-Inferenz nicht, solange kein komprimiertes C++-Format existiert; die
Qualität auf 200 Patches ist zudem mit Rauschen behaftet. INT8 ist ein
Kandidat für einen späteren Contract-Wechsel (76 % kleinere Datei, F1 −0,001).

## 7. Reproduzierbarkeit und Fortsetzen

* Seeds: `train_neural.py` 20261212, `train_noise.py` 20261220, Splits +1/+2/+3.
* Checkpoints: `training/checkpoints/*.pt` mit Modell, Optimizer, Scheduler,
  Epoche, Patience, History (NoiseNet-S) bzw. Modell + Contract (ResonanceNet-S).
* Metriken: `training/checkpoints/*_metrics.json`.
* Gewichte: `Source/ai/NeuralWeights.h`, `Source/ai/NoiseWeights.h`; Hashes in
  `MODEL_REGISTRY.md`.
* `training/dataset/`, `training/checkpoints/`, `training/export/` sind
  gitignored und werden aus den Skripten neu erzeugt.

## 8. Hardware-Grenzen und offene Punkte

* Keine Messung auf dem MacBook Air M3, kein Core ML, keine NVIDIA-GPU.
* Kein Training/Fine-Tuning auf echten Raum-, Gesangs- oder Instrumenten-
  aufnahmen (keine lizenzierten Daten im Repository).
* Großes Core-ML-Modell (`training/model.py`, 1 210 513 Parameter) ist nur als
  Konstruktion/Exportpfad vorhanden und **nicht trainiert**.
* Ein gemeinsamer Trainings-Orchestrator (Konfigurationsdatei, automatischer
  Architekturvergleich über mehrere Läufe) fehlt noch; die Einzelskripte sind
  deterministisch und per CLI parametrierbar.
