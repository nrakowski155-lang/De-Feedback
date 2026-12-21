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

## 3. Netzwerk B – NoiseNet-S v2 und NoiseSuppressor

Das Netz erkennt, **in welchen Bändern ein gewolltes Signal** (Sprache, Gesang,
Musik) vorhanden ist; die Unterdrückung macht die DSP-Stufe.

### 3.1 NoiseNet-S v2

| Eigenschaft | Wert |
| --- | --- |
| Architektur | Vier Eingangskanäle: Bandpegel, Δ zu vor 8 Frames, Δ zu vor 32 Frames, lokaler Spektralkontrast (Mittel ±4 Bänder relativ zum Band, /9). CNN 4→16→16 (Kernel 3), Squeeze-Excitation 16→8→16, lokaler Skip-Kopf je Band, kausaler GRU 32 über 64 Frames, Presence- und Noise-Clip-Kopf |
| Eingang | Derselbe 64×256-Patch wie Netz A (neueste Frame zuletzt, dB 0…1), jede 4. Frame als 64 Frames |
| Ausgang | `presence[64]` (kalibrierte Wahrscheinlichkeit für gewollte Quelle je Band), `noiseClip` (nur Rauschen) |
| Parameter | **105 002** float32 (~0,42 MB), `Source/ai/NoiseWeights.h`, SHA-256 `7d40a197…3216` |
| Training | `training/train_noise.py`: 6000 gemischte 4-s-Patches (echte LibriSpeech-Sprache + synthetische Quellen, 8 Rauschtypen, SNR −8…+28 dB und 28–42 dB, Raum-/Air-Augmentierung), 36 Epochen, Early Stop; Temperatur-Skalierung (T 1,2785 / 1,5087) auf Validierung |
| Hold-out | Mixed-Test 400 (247 echte Sprache): F1 **0,925**, P 0,892 / R 0,961, Brier 0,049, ECE 0,030, Slice echte Sprache F1 0,927; Synthetic-Test 400 F1 0,935; Legacy-Synthetic 200 F1 0,934. Alte v1 auf Mixed-Test: F1 0,695 |
| Inferenz | `Source/ai/NoiseMaskModel.cpp`, CPU, allocation-free, p95 **rund 8,3 ms/Patch** (20×20 Aufrufe, 2 vCPUs: 8,30–8,83 ms in vier Läufen, frühere Stichproben 7,99–8,35 ms) |
| C++ = PyTorch | max. Abweichung **2,98e-7** (Presence), **3,73e-9** (Clip), Referenz `tests/NoiseReference.h` |

### 3.2 NoiseSuppressor (Hybrid-DSP)

`Source/dsp/NoiseSuppressor.h/.cpp`, integriert in `defb::Engine`:

1. Kausale STFT: periodische Hann-Analyse und -Synthese, 2048 Punkte, Hop 256.
2. Bandpegel in 64 Mel-Bändern (100 Hz–16 kHz).
3. Präsenz je Band: frische KI-Maske (≤ 500 ms) oder **klassischer Fallback**
   (Minimum-Statistics-Rauschboden, ~0,5 s Anstiegszeit).
4. Band-Gain: `−reductionDb × Mode-Faktor × Tiefton-Schutz × (1 − presence)
   × Pegel-Gate`. Modi: `Speech` 100 %, `Vocals` 80 %, `Music` 50 %; in
   `Music` bleiben Bänder mit `presence > 0.25` zusätzlich unangetastet.
   Bänder unterhalb 1,5 kHz erhalten nur 20 % der Absenkung, damit
   Sprachgrundton und erste Formanten erhalten bleiben.
5. Glättung: über die Frequenz (3 Bänder). Zeitlich greift die Absenkung im
   aktuellen Frame; die Erholung halbiert den Restabstand pro Hop (~15 ms).
6. Hermitesche Spiegelung der Spektralbins, inverse FFT, Overlap-Add mit COLA-
   Normierung (Summe der Hann²-Fenster = 3).

| Eigenschaft | Wert |
| --- | --- |
| Zusätzliche Latenz (aktiv) | **2047 Samples**: 42,65 ms @ 48 kHz, 21,32 ms @ 96 kHz, 10,66 ms @ 192 kHz |
| Latenz (aus / `reductionDb = 0`) | **0 Samples**, Stage wird nicht aufgerufen |
| Rekonstruktion bei Gain 1 | max. Fehler **1,19e-7** (verzögertes Eingangssignal) |
| Einstellbereich | 0 … 24 dB maximale Absenkung (Tiefton-Schutz unter 1,5 kHz: 20 %) |
| Verstärkung | niemals (Gains ≤ 0 dB) |
| Allokation im Audio-Thread | 0 (`tests/noise_test.cpp`) |
| Schutz | Maske veraltet/fehlt → klassischer Fallback; `Analyze`/`Manual`/`Off` ändern das Audio nicht |
| End-to-End | 5 gehaltene Sprecher, 8 dB SNR, 12 dB, 6,5 s, ab 2 s (nach KI-Warm-up): Speech SI-SDR **+1,61 dB**, STOI **−0,016**; Vocals +1,50 / −0,011; Music +1,05 / −0,009. Kein Clip verliert SI-SDR. In einer separaten Python-STFT-Simulation mit linearer Vollband-Absenkung (nicht C++-Harness) erreichte eine Orakel-Bandmaske +2,42 dB / −0,035; die STOI-Einbuße ist also eine Eigenschaft der Band-Gain-Unterdrückung bei 8 dB SNR, kein Modellfehler. |

## 4. Netzwerk C – Adaptive Signalanalyse (Kontext)

Ein eigenes Kontextmodell (Sprache/Gesang/Musik/Stille) ist **nicht
implementiert**. Begründung nach der Vorgabe „nur bei nachweisbarem Vorteil“:

* Der Kontext, der die Engine heute steuert, ist bereits messbar vorhanden:
  Harmonie-/Stabilitäts-/Wachstumsmerkmale im Feedback-DSP, Band-Präsenz von
  Netz B und die expliziten Betriebsmodi (`NoiseMode`, Feedback-Modi, Presets).
* Ein zusätzliches Kontextnetz braucht reale, lizenzierte Aufnahmen für einen
  belastbaren Hold-out-Vergleich. LibriSpeech liefert nur trockene Lesesprache;
  Musik, Gesang und Raumaufnahmen fehlen weiterhin (siehe `DATASET_LICENSES.md`).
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
Automation erreichbar. Die Parameter `noiseReduction` und `noiseMode` sind im
Plugin registriert; **Bedienelemente im Editor und eigene Presets für die
sieben Modi wurden nicht ergänzt** (kein GUI-Lauf in der VM, siehe
`DEVELOPMENT_PROGRESS.md`).

## 7. Latenzbilanz

| Anteil | Wert |
| --- | --- |
| Feedback-Modul (Notches, Analyse) | 0 Samples; Analyse asynchron, ~70 ms bis zur ersten Schutzreaktion (gemessen) |
| Netz A Inference | 8,30 ms/Patch auf 2 vCPUs (Worker, nicht im Audiopfad) |
| Noise-Modul (aktiv) | 2047 Samples = 42,65 ms @ 48 kHz |
| Netz B Inference | rund 8,3 ms/Patch p95 auf 2 vCPUs (Worker; 8,30–8,83 ms in vier Läufen) |
| Host-Puffer (Gesamtlatenz des Systems) | vom Host bestimmt, nicht Teil dieses Plugins |

Die Latenz des Noise-Moduls meldet das Plugin über `setLatencySamples()` in
`prepareToPlay()`. Wird `noiseReduction` zur Laufzeit von 0 auf > 0 geändert,
muss der Host das Plugin neu vorbereiten (oder die Latenz neu abfragen), damit
die gemeldete Latenz aktualisiert wird — dokumentierte Einschränkung.
