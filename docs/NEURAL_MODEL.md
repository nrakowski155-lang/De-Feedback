# ResonanceNet-S – trainiertes neuronales Netz

Stand: 2026-12-13. Dieses Dokument beschreibt das Modell, das **tatsächlich im
Plugin läuft**, seine Herkunft, das Training und die gemessenen Ergebnisse.
Zielwerte sind als Ziel markiert; alle anderen Zahlen sind in dieser
Linux-VM mit 2 Kernen gemessen.

## 1. Kurzfassung

| Punkt | Wert |
| --- | --- |
| Modell | ResonanceNet-S, kausales CNN + GRU |
| Parameter | **104 609** (float32, ca. 0,42 MB) |
| Eingang | 64 Bänder × 64 Frames, 2 Kanäle (Pegel, Wachstum) |
| Ausgänge | Bandmaske [64], Clip-Wahrscheinlichkeit [1] |
| Gewichte | `Source/ai/NeuralWeights.h`, eingebettet, SHA-256 `e5b2aed9…` |
| Inferenz | **8,30 ms/Patch** in dieser VM, ein Thread, `-O2` |
| Training | 34 Epochen, 86,7 s auf 2 CPU-Kernen, 1500 Patches |
| Datensatz | vollständig synthetisch, aus diesem Repository erzeugt |
| Status | trainiert, integriert, gegen PyTorch und im DSP-Korpus geprüft |

Das Modell ist **kein** zufällig initialisiertes Netz und **keine** als KI
bezeichnete Heuristik. Die Gewichte stammen aus dem reproduzierbaren Lauf in
`training/train_neural.py`; die C++-Inferenz ist bitgenau gegen die
PyTorch-Ausgabe getestet.

## 2. Architektur

```
Patch 64 Bänder × 256 Frames (Plugin-Vertrag, neueste Frame zuletzt)
   │  jede 4. Frame → 64 Frames; pro Frame:
   │  Kanal 0 = Pegel, Kanal 1 = Pegel − Pegel vor 32 Frames (~0,68 s)
   ▼
Conv1d 2 → 16, Kernel 3 über Bänder, ReLU      (64 Bänder bleiben erhalten)
Conv1d 16 → 16, Kernel 3 über Bänder, ReLU
   ▼
Flatten 16 × 64 = 1024 pro Frame
   ▼
GRU, 32 Hidden Units, 1 Lage, kausal über die 64 Frames
   ▼
Lineare Köpfe
   ├─ Sigmoid → Bandmaske [64]   (Feedback-Wahrscheinlichkeit je Band)
   └─ Sigmoid → Clip [1]         (Feedback im Patch)
```

* **Kausal:** die GRU verarbeitet nur vergangene und aktuelle Frames; es gibt
  keinen Lookahead und keine zusätzliche Latenz im Audiopfad.
* **Frequenzrichtung:** die Faltungen laufen über die Bänder, nicht über die
  Zeit. Dadurch sieht das Netz die spektrale Nachbarschaft eines Peaks, ohne
  Zeitfenster zu verschieben.
* **Wachstumskanal:** der zweite Eingangskanal ist die Differenz zum Pegel vor
  32 Frames. Ein Howl steigt dort deutlich, eine gehaltene Stimme nicht. Dieser
  eine Kanal war der entscheidende Unterschied: ohne ihn erreichte das Modell
  F1 0,73, mit ihm 0,865 (gleicher Datensatz, gleiche Epochenzahl).
* **Multi-Task:** Bandmaske für die Frequenzlokalisierung, Clip-Kopf für die
  Patch-Entscheidung. Der DSP nutzt die Bandmaske; der Clip-Wert dient der
  Diagnose und der Ablationsmessung.

### Sample-Rate-Verhalten

Das Training läuft bei 48 kHz mit 2048-Punkte-FFT und 256-Sample-Hop. Damit
sich das Modell bei 96 und 192 kHz nicht ein kürzeres Zeitfenster ansieht,
normiert die Engine beide Größen auf die Trainingsbedingungen:

| Host-Rate | Analyse-Hop | AI-Frame-Dezimierung | AI-FFT | Patch-Fenster |
| --- | --- | --- | --- | --- |
| 44,1/48 kHz | 256 Samples | 1 | 2048 | 1,365 s (48 kHz) |
| 88,2/96 kHz | 256 Samples | 2 | 4096 | 1,365 s |
| 176,4/192 kHz | 256 Samples | 4 | 8192 | 1,365 s |

* Die **Frame-Dezimierung** schreibt nur jeden 2. bzw. 4. Analyseframe in den
  Patch. Der Patch bleibt damit 256 × 5,33 ms lang; die Detektion selbst läuft
  unverändert mit ihrer nativen Frame-Rate.
* Die **AI-FFT** wird mit der Rate größer (2048 → 4096 → 8192), damit das
  Analysefenster bei ~42,7 ms bleibt und die Mel-Bänder die gleiche Breite
  sehen wie im Training. Der Detektor behält seine schnelle 2048-FFT.
* Der Patch wird weiterhin etwa alle 10,7 ms veröffentlicht; die Inferenz
  bleibt im Worker.

Gemessen mit echten Engine-Patches (je 6 positiv, 6 negativ) bei 96 und
192 kHz: Band-F1 **1,00**, FPR **0,00**; die Analyse läuft mit **15,8×** bzw.
**7,6×** Echtzeit auf 2 vCPUs. Das ist ein kleiner synthetischer Korpus; die
Aussage gilt für diese Signale, nicht für reale Bühnen.

## 3. Trainingsdaten

Der Datensatz wird vollständig von `training/train_neural.py` und
`training/synthesize.py` erzeugt. Es werden **keine** fremden Aufnahmen
verwendet; damit gibt es keine Lizenzfrage bei den Daten.

Jeder Patch ist ein 9-s-Programm bei 48 kHz:

* **Programm:** zur Hälfte ein ruhiges Pad mit wechselnden Akkorden, zur Hälfte
  ein dichter Live-Mix mit Bar-Hüllkurve, sechs Harmonischen je Stimme und
  lauten Drums (bewusst nah am C++-Testkorpus).
* **Positiv (ca. 40 %):** eine oder zwei exponentiell anwachsende Resonanzen
  (0,05 … 0,32 Amplitude, 1 … 3 s Anstieg), die **am Ende des Signals** ihren
  Peak erreichen. Damit zeigt das Live-Fenster genau die Wachstumsphase.
  Eine zweite, leicht verstimmte Komponente macht den Peak realistisch breit.
* **Harte Negative (ca. 30 %):** gehaltene Vokale mit Formanten, Orgel/Flöte,
  reine Sinustöne, dreiteilige stabile Harmonische. Sie laufen bis zum Ende des
  Signals, damit sie sicher im Live-Fenster liegen. Genau diese Signale darf das
  Plugin nicht absenken.
* **Programm ohne Störung (ca. 30 %):** nur Bett und Rauschen.
* **Label:** die Bänder um die Resonanzfrequenz (±1 Band) sind 1, alle anderen
  0; Clip-Label 1, sobald eine Resonanz vorhanden ist.
* **Split:** 1500 Training, 250 Validierung, 400 Test, getrennte Seeds
  (20261213/14/15). Jeder Patch stammt aus einer eigenen Synthese, es gibt
  keine Wiederverwendung derselben Aufnahme in mehreren Splits.

Das ist ein **synthetischer** Datensatz. Er lehrt das spektrale und zeitliche
Muster eines wachsenden Howls gegenüber stabilen tonalen Signalen, ersetzt aber
keine echten Raum- und Mikrofonaufnahmen. Die Grenze ist in §8 dokumentiert.

## 4. Training

| Einstellung | Wert |
| --- | --- |
| Framework | PyTorch 2.15.0+cpu, NumPy 2.5.5 |
| Loss | BCE mit Gewicht `1 + 16·y` + Dice + 0,5 · Clip-BCE |
| Optimierer | AdamW, lr 2e-3, weight decay 1e-4 |
| Scheduler | Cosine Annealing über 34 Epochen |
| Batch | 32 |
| Gradient Clipping | 1,0 |
| Early Stopping | Patience 6, bestes Val-Loss 0,1038 |
| Training | 34 Epochen, 86,7 s (2 Kerne, CPU) |
| Datengenerierung | 400,8 s (einmalig, danach Cache) |
| Seed | 20261212 |

Der Loss bestraft Bandfehler außerhalb der Resonanz, Dice erzwingt eine
zusammenhängende Maske, und der Clip-Kopf lernt die Patch-Entscheidung. Der
Wachstumskanal macht die Unterscheidung „steigend vs. stabil“ explizit.

## 5. Ergebnisse auf dem Hold-out-Set

400 Patches, Seed 20261215, nie im Training gesehen. Bandmetriken bei der
Trust-Schwelle 0,70 (ab dort darf die Maske den Music Guard überstimmen);
Clip-Metriken bei 0,5.

| Metrik | ResonanceNet-S | Eingebaute Heuristik |
| --- | --- | --- |
| Band-Precision | **0,835** | 0,366 |
| Band-Recall | **0,898** | 0,656 |
| Band-F1 | **0,865** | 0,470 |
| Clip-Recall | **0,981** | 1,000 |
| Clip-FPR | **0,021** | 0,846 |

Die Heuristik erkennt jeden Patch als Feedback (Clip-FPR 0,846); das Netz
verwechselt nur 2,1 % der negativen Patches. Bei gleicher Recall-Anforderung
ist die Bandlokalisierung deutlich präziser.

### Ablation im C++-Plugin-Pfad

32 Patches wurden mit der echten Engine-Analyse erzeugt (16 wachsende
Resonanzen, 8 Musik ohne Störung, 8 gehaltene harmonische Töne) und mit beiden
Modellen bewertet. Der Test läuft in `tests/dsp_test.cpp`
(`testNeuralAblation`).

| Modell | Precision | Recall | F1 | FPR |
| --- | --- | --- | --- | --- |
| ResonanceNet-S | **1,00** | **1,00** | **1,00** | **0,00** |
| Eingebaute Heuristik | 0,50 | 1,00 | 0,67 | 1,00 |

Das ist ein kleiner, synthetischer Korpus, kein Feldsatz. Er zeigt aber den
Mechanismus: das gelernte Modell trennt wachsende Resonanzen von stabilen
harmonischen Tönen, die Heuristik nicht.

## 6. Integration in C++

* `Source/ai/NeuralMaskModel.cpp` liest die constexpr-Gewichte und rechnet
  Conv1d + GRU + Köpfe von Hand. Keine externe Laufzeit, kein Netzwerk, keine
  Allokation nach dem Konstruktor.
* Der AI-Worker (`AiWorkerThread` in `Source/PluginProcessor.cpp`) ruft
  `infer()` außerhalb des Audio-Callbacks auf. Der Patch kommt über den
  Seqlock, die Maske geht über die lock-free Queue zurück.
* Modellwahl: installiertes Core ML → ResonanceNet-S → Built-in-Heuristik.
  Das eingebettete Netz ist der Standard, Core ML ist nur ein optionaler,
  schnellerer Host für ein größeres Modell.
* Statuszeile: `NEURAL` mit der tatsächlichen Konfidenz.
* `tests/NeuralReference.h` enthält drei Hold-out-Patches und die
  PyTorch-Ausgaben. Der Test vergleicht die C++-Inferenz damit; die maximale
  Abweichung ist **1,79e-7** (float32-Rundung).
* Die Gewichte liegen als `inline constexpr float` im Binary. Ein fehlendes
  oder beschädigtes Modell kann nicht auftreten; die Integrität ist an den
  Build gebunden. Der SHA-256 der Header-Datei steht in §1.
* Zusätzliche Latenz: **0 Samples**. Die Inferenz läuft asynchron und darf
  jederzeit ausfallen, ohne den Audiopfad zu blockieren.

## 7. Reproduzieren

```bash
python3 -m venv .venv && source .venv/bin/activate
pip install -r training/requirements.txt

# 1500/250/400 Patches erzeugen, 34 Epochen trainieren, Gewichte exportieren
python3 training/train_neural.py --train 1500 --val 250 --test 400 --epochs 34

# C++-Inferenz und Ablation prüfen
g++ -O2 -std=c++20 -I Source -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp -o /tmp/defb_tests && /tmp/defb_tests
```

Der Lauf braucht nur CPU. Auf Apple Silicon wird kein MPS verwendet, weil das
Modell klein genug ist; das Training bleibt deterministisch und überall
reproduzierbar. Der Datensatz-Cache liegt unter `training/dataset/cache/` und
ist git-ignoriert.

## 8. Grenzen und offene Punkte

1. **Nur synthetische Daten.** Es gibt keine lizenzierten realen Raum-,
   Mikrofon- oder Gesangsaufnahmen in diesem Repository. Precision/Recall auf
   echten Bühnen ist damit **nicht** belegt. Vor einem kommerziellen Release
   sind echte Loops und ein Hold-out je Raum/Instrument nötig.
2. **Keine M3-Messung.** 8,30 ms/Patch sind auf 2 vCPUs gemessen. Auf Apple
   Silicon ist der Wert voraussichtlich deutlich kleiner; das ist eine
   Erwartung, keine Messung.
3. **Der Clip-Kopf steuert nichts.** Die Engine nutzt nur die Bandmaske. Der
   Clip-Wert ist Diagnose und Ablationsmetrik.
4. **Kleine Testkorpora.** Der C++-Ablationstest hat 32 Patches. Die
   Python-Messung hat 400 Patches. Beides sind synthetische Verteilungen.
5. **Core ML ist weiterhin optional.** Das große CNN+GRU aus
   `training/model.py` (1,21 Mio. Parameter) wird nur genutzt, wenn ein
   trainiertes `.mlmodelc` installiert ist. Es ist nicht Teil dieses Laufs.
6. **Kein echter Hörtest.** Die Klangwirkung auf Stimme und Gesang wurde nicht
   von Menschen bewertet; die DSP-Tests prüfen nur messbare Größen.
7. **Hochraten-Test ist klein.** Die 96/192-kHz-Ablation nutzt 12 Patches pro
   Rate. Sie belegt die Normierung, ersetzt aber keinen Feldsatz. Bei 44,1 kHz
   ist das Patch-Fenster rund 9 % länger als im Training (1,49 s), weil die
   Frame-Dezimierung ganzzahlig ist.
