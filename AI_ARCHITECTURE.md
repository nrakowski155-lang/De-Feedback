# AI-Architektur – De-Feedback

Stand: 2026-12-21. Dieses Dokument beschreibt die neuronale Audio-Engine, wie
sie **im Repository implementiert und getestet** ist. Zielwerte sind als Ziel
markiert; alle anderen Zahlen stammen aus Messungen in dieser Linux-VM
(2 vCPUs, 3 GB RAM) oder aus den im Repository dokumentierten Vorläufen.

## 1. Überblick

Die Engine ist eine **Hybridarchitektur**: neuronale Netze entscheiden *wo* und
*ob* etwas zu tun ist, klassische Signalverarbeitung tut die Audioarbeit. Kein
Netz rekonstruiert das vollständige Zeitsignal; beide Netze laufen
asynchron im AI-Worker und nie im Audio-Callback.

```
Eingang (Stereo/Mono, 44,1–192 kHz)
  │
  ├─► DSP-Engine (0 Samples Latenz, kausal)
  │     ├─ Analyse: 2048-FFT, Hop 256 (5,33 ms @ 48 kHz), dual L/R
  │     ├─ Bestätigung: 4096-FFT, Tracking, Music Guard, Prädiktion
  │     ├─ 24 adaptive Peaking-Notches (Koeffizienten geglättet)
  │     └─ Netz B: NoiseSuppressor (nur wenn noiseReductionDb > 0)
  │          2048-FFT/Hop 256 STFT-OLA, Band-Gains aus Präsenzmaske
  │          Latenz: 2047 Samples (42,65 ms @ 48 kHz)
  │
  └─► 64x256-Patch (Seqlock, ~10,7 ms)
        ├─► AI-Worker → Netz A ResonanceNet-S → Feedback-Bandmaske
        └─► AI-Worker → Netz B NoiseNet-S    → Präsenz-Bandmaske
              (beide über lock-free SPSC-Queue zurück, max. 500 ms alt)
```

## 2. Netzwerk A – ResonanceNet-S (Feedback-Erkennung)

Bestehendes, trainiertes Modell (`Source/ai/NeuralMaskModel.cpp`,
`Source/ai/NeuralWeights.h`). Details in `docs/NEURAL_MODEL.md`.

| Eigenschaft | Wert |
| --- | --- |
| Architektur | Kausales CNN über 64 Bänder (2→16→16 Kanäle, Kernel 3) + GRU 32 |
| Eingang | 64 Bänder × 64 Frames (jede 4. Frame aus dem 256-Frame-Patch) |
| Kanäle | Bandpegel + Differenz zu vor 32 Frames (Wachstum) |
| Ausgang | Bandmaske [64], Clip-Wahrscheinlichkeit [1] |
| Parameter | 104 609 float32 (~0,42 MB) |
| Aufgabe | Wachsende, schmalbandige, stationäre Resonanz von gehaltenen Tönen/Sprache/Musik trennen |
| Rolle | Zusatz-Evidenz (+8 dB Prominenz), kein Veto gegen DSP-Erkennungen |

## 3. Netzwerk B – NoiseNet-S und NoiseSuppressor (Rauschunterdrückung)

Neu in diesem Entwicklungsschritt. Das Netz erkennt, **in welchen Bändern ein
gewolltes Signal** (Sprache, Gesang, Musik) vorhanden ist; die Unterdrückung
macht die DSP-Stufe.

### 3.1 NoiseNet-S

| Eigenschaft | Wert |
| --- | --- |
| Architektur | Gleiche kompakte Familie wie Netz A: CNN 2→16→16 + GRU 32 |
| Eingang | Derselbe 64×256-Patch wie Netz A (neueste Frame zuletzt, dB 0…1) |
| Ausgang | `presence[64]` (Wahrscheinlichkeit für gewollte Quelle je Band), `noiseClip` (nur Rauschen) |
| Parameter | 104 609 float32 (~0,42 MB), `Source/ai/NoiseWeights.h` |
| Training | `training/train_noise.py`, 24 Epochen, vollständig synthetisch |
| Inferenz | `Source/ai/NoiseMaskModel.cpp`, CPU, allocation-free, p95 **8,37 ms/Patch** (2 vCPUs) |
| C++ = PyTorch | max. Abweichung **2,38e-7** (Referenz `tests/NoiseReference.h`) |

### 3.2 NoiseSuppressor (Hybrid-DSP)

`Source/dsp/NoiseSuppressor.h/.cpp`, integriert in `defb::Engine`:

1. Kausale STFT: periodische Hann-Analyse und -Synthese, 2048 Punkte, Hop 256.
2. Bandpegel in 64 Mel-Bändern (100 Hz–16 kHz).
3. Präsenz je Band: frische KI-Maske (≤ 500 ms) oder **klassischer Fallback**
   (Minimum-Statistics-Rauschboden, ~0,5 s Anstiegszeit).
4. Band-Gain: `-reductionDb × (1 − presence) × Mode-Faktor × Pegel-Gate`.
   Modi: `Speech` 100 %, `Vocals` 80 %, `Music` 50 % und in `Music` bleiben
   Bänder mit `presence > 0.25` unangetastet.
5. Glättung: über die Frequenz (3 Bänder) und über die Zeit je FFT-Bin
   (Absenken ~15 ms, Erholen ~120 ms → kein Pumpen).
6. Hermitesche Spiegelung der Spektralbins, inverse FFT, Overlap-Add mit COLA-
   Normierung (Summe der Hann²-Fenster = 3).

| Eigenschaft | Wert |
| --- | --- |
| Zusätzliche Latenz (aktiv) | **2047 Samples**: 42,65 ms @ 48 kHz, 21,32 ms @ 96 kHz, 10,66 ms @ 192 kHz |
| Latenz (aus / `reductionDb = 0`) | **0 Samples**, Stage wird nicht aufgerufen |
| Rekonstruktion bei Gain 1 | max. Fehler **1,19e-7** (verzögertes Eingangssignal) |
| Einstellbereich | 0 … 24 dB maximale Absenkung |
| Verstärkung | niemals (Gains ≤ 0 dB) |
| Allokation im Audio-Thread | 0 (`tests/noise_test.cpp`) |
| Schutz | Maske veraltet/fehlt → klassischer Fallback; `Analyze`/`Manual`/`Off` ändern das Audio nicht |

## 4. Netzwerk C – Adaptive Signalanalyse (Kontext)

Ein eigenes Kontextmodell (Sprache/Gesang/Musik/Stille) ist **nicht
implementiert**. Begründung nach der Vorgabe „nur bei nachweisbarem Vorteil“:

* Der Kontext, der die Engine heute steuert, ist bereits messbar vorhanden:
  Harmonie-/Stabilitäts-/Wachstumsmerkmale im Feedback-DSP, Band-Präsenz von
  Netz B und die expliziten Betriebsmodi (`NoiseMode`, Feedback-Modi, Presets).
* Ein zusätzliches Kontextnetz bräuchte reale, lizenzierte Aufnahmen für einen
  belastbaren Hold-out-Vergleich. Solche Daten liegen nicht vor (siehe
  `DATASET_LICENSES.md`); auf rein synthetischen Daten wäre ein Vorteil nicht
  aussagekräftig.
* Nächster messbarer Schritt: Prototyp `training/eval_context.py` gegen die
  heuristische Basis (spektrale Flachheit, Harmonicity, Energie) auf dem
  synthetischen Simulator **und** auf realen Daten; Integration nur, wenn
  Kontextfehler und Rechenzeit die Heuristik klar schlagen.

## 5. Entscheidungs- und Sicherheitsregeln

* **Kein KI-Veto:** Netze können Erkennung verstärken, nie eine DSP-Erkennung
  verwerfen. Ohne frische Maske läuft reiner DSP.
* **Stale-Mask-Grenze:** 500 ms für beide Netze.
* **Modellwahl:** eingebettete float32-Gewichte sind Teil des Binaries; ein
  fehlendes Modell kann nicht auftreten. Core ML ist optional für das große
  Netz (nicht trainiert, siehe `MODEL_REGISTRY.md`).
* **Unterdrückung nur wo nötig:** Notches nur für bestätigte Howls, Noise-Gains
  nur in Bändern ohne gewollte Quelle und oberhalb des absoluten Gates.
* **Gewaltige Ausgaben:** `presence`/Notch-Tiefen werden geklemmt, Gains ≤ 0 dB,
  der Residualloop wird weiterhin breitbandig um max. 6 dB gesenkt.

## 6. Betriebsmodi und Zuordnung

| Modus | Bedeutung heute |
| --- | --- |
| Live Speech | Feedback `Hunt`, `NoiseMode = Speech`, Preset „Speech“ |
| Live Vocals | Feedback `Hunt`, `NoiseMode = Vocals`, Preset „Live Vocal“ |
| Live Music | Feedback `Hunt`, `NoiseMode = Music`, Preset „Full Band“/„Worship“ |
| Conference | `Hunt`, `NoiseMode = Speech`, Preset „Conference“ |
| Studio | Feedback `Dynamic`, `NoiseMode = Vocals` oder `Music`, Preset „Studio Dynamic“ |
| Ultra Low Latency | `noiseReduction = 0` (0 Samples Zusatzlatenz), Preset „Monitor Max“ |
| Maximum Quality | `noiseReduction > 0` (z. B. 12–18 dB) in `Speech`/`Vocals`, Preset „Podcast Studio“ |

Die Zuordnung ist als Parameterkombination/Preset dokumentiert und über Host-
Automation erreichbar. Die neuen Parameter `noiseReduction` und `noiseMode`
sind im Plugin registriert; **Bedienelemente im Editor und eigene Presets für
die sieben Modi wurden in diesem Schritt nicht ergänzt** (kein GUI-Lauf in der
VM, siehe `DEVELOPMENT_PROGRESS.md`).

## 7. Latenzbilanz

| Anteil | Wert |
| --- | --- |
| Feedback-Modul (Notches, Analyse) | 0 Samples; Analyse asynchron, ~70 ms bis zur ersten Schutzreaktion (gemessen) |
| Netz A Inference | 8,30 ms/Patch auf 2 vCPUs (Worker, nicht im Audiopfad) |
| Noise-Modul (aktiv) | 2047 Samples = 42,65 ms @ 48 kHz |
| Netz B Inference | 8,37 ms/Patch auf 2 vCPUs (Worker) |
| Host-Puffer (Gesamtlatenz des Systems) | vom Host bestimmt, nicht Teil dieses Plugins |

Die Latenz des Noise-Moduls meldet das Plugin über `setLatencySamples()` in
`prepareToPlay()`. Wird `noiseReduction` zur Laufzeit von 0 auf > 0 geändert,
muss der Host das Plugin neu vorbereiten (oder die Latenz neu abfragen), damit
die gemeldete Latenz aktualisiert wird — dokumentierte Einschränkung.
