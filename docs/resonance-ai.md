# ResonanceAI – Umsetzungsstand

Diese Datei gleicht die technische Spezifikation (M3 / 16 GB, Logic Pro, AUv2)
mit dem ab, was im Repository tatsächlich implementiert und **verifiziert** ist.
Zielwerte sind als Ziel markiert; gemessene Werte stehen nur dort, wo sie in
diesem Workspace reproduzierbar waren.

## 1. Kurzfassung

| Bereich | Status |
|---|---|
| AU/VST3-Plugin (JUCE 8.0.9, C++20, Logic) | implementiert, macOS-Build in CI |
| DSP-Engine (Dual-FFT, 24 Notches, Auto-Q, adaptive Tiefe) | implementiert, **224 Checks grün** |
| AI-Vertrag (64 × 256 Patch, Bandmaske, Lock-free-Queue) | implementiert, **getestet** |
| Built-in-Maskenmodell (Fallback ohne Core ML) | implementiert, **getestet** |
| Core-ML-Bridge (FP16, CPU/NE/All, Warm-up, Fallback) | implementiert, **nicht kompiliert** (macOS-only) |
| Trainings-Pipeline (PyTorch → Core ML) | implementiert; großer Pfad nicht ausgeführt |
| ResonanceNet-S (eingebettet) | **trainiert, integriert, geprüft** |
| Großes CNN+GRU (Core ML, 1,21 Mio.) | Pipeline vorhanden, **nicht trainiert** |
| M3-Benchmark (p95, Speicher, CPU, Dropouts) | **nicht gemessen** |
| Logic-Ladevorgang / GUI | **nicht geprüft** (kein macOS/Display hier) |

## 2. Signalweg

```
Eingang ─┬─► 2048-FFT, Hop 256 ─► Spektralboden ─► Peaks ─► 4096-FFT
         │      (5,33 ms)           (1/3 Oktave)            │
         │                                                  ├─► Frequenz (≈0,3 Hz)
         │                                                  └─► Breite ─► Auto-Q
         │
         │   64×256-Patch (Seqlock) ─► AI-Worker ─► Core ML / ResonanceNet-S / Built-in
         │                                  │
         │                                  └─► Bandmaske (SPSC-Queue)
         │                                                  │
         │                                                  ▼
         └─► Kandidaten ─► Tracker ─► Notch-Ziele (max. 24) ─► Kerbfilter ─► Ausgang
```

Der Audio-Thread:

* alloziert nicht, blockiert nicht, wartet nie auf die KI,
* veröffentlicht den Patch über ein Seqlock (nur Schreiben, kein Lock),
* liest die Maske über eine lock-free SPSC-Queue (nur Pop),
* filtert kausal mit RBJ-Peaking-Biquads ⇒ **0 Samples zusätzliche Latenz**.

## 3. Spezifikation → Implementierung

| Spezifikation | Umsetzung | Verifikation |
|---|---|---|
| 2048-FFT, Hop 256 | `Engine::kFftSize/kHop` | Tests, Patch-Contract |
| 4096-FFT zur Bestätigung | `Engine::refineTracks`, alle 16 Hops | 1237,4 Hz → 0,3 Hz Fehler |
| 24 Notches, davon fixe Filter per LOCK | `Engine::kMaxNotches = 24` | Budget-Test, Extremtest, Lock-Test |
| Automatischer Q | −6-dB-Breite der 4096-FFT → Q 8…80, durch WIDTH begrenzt | Test: Q = 80 bei WIDTH 80 |
| Adaptive Absenkung | 80–100 % der Depth, abhängig von Prominenz | Demo: 15,5–16,8 dB bei Depth 18 |
| Attack/Release, Auto-Release | Tracker + `releaseMs` im Dynamic-Modus | Dynamic-Test |
| Music Guard | Harmonischen-/Wachstums-/Pegeltest | 12 s Programm ohne Fehlauslösung |
| 64 × 256 Features, band-major | `Engine::patch_`, `publishPatch` | Patch-Test: 16 384 Werte, 0…1 |
| CNN + GRU, ~1,2 Mio. Parameter | `training/model.py` | 1 210 513 Parameter (Konstruktion, `assert`) |
| FP16, < 10 MB | `export_coreml.py` (`ct.precision.FLOAT16`) | ~2,4 MB Gewichte (Konstruktion) |
| CPU + Neural Engine | `MLModelConfiguration.computeUnits` | nicht gemessen |
| Worker-Thread, kein RT-Zugriff | `AiWorkerThread` in `PluginProcessor.cpp` | Code-Review |
| Fallback bei Verzögerung/Ausfall | Maske > 500 ms ⇒ reiner DSP | Masken-/Status-Test |
| Modell vor Audio laden/wärmen | Laden im Konstruktor, Warm-up im Bridge-Load | Code-Review |
| Mono/Stereo, 44,1–192 kHz | Busse, `prepare(sampleRate)` | 44,1/48/96/192 kHz in Tests |
| KI-Patch zeitlich/fft-normiert | Dezimierung 1/2/4, AI-FFT 2048/4096/8192 | F1 1,00/FPR 0,00 bei 96/192 kHz |
| 32-bit Float | JUCE-Pfad | – |
| Kein Kopieren von Konkurrenzsoftware | eigene DSP-/ML-Implementierung | – |

> Hinweis zum Kontextfenster: 64 Bänder × 256 Frames bei einem Hop von 256
> Samples ergeben 1,37 s bei 48 kHz. Die Spezifikation nennt zusätzlich ~341 ms,
> was 64 Frames entspräche. Implementiert ist die Tensorform **64 × 256**, weil
> sie zu Hop 256 und dem 2048er-Fenster passt; das Modell sieht damit gut eine
> Sekunde Vorgeschichte, was gehaltene Gesangsnoten von Feedback unterscheidbar
> macht. Bei 96/192 kHz werden die AI-Frames dezimiert und die AI-FFT auf
> 4096/8192 verlängert, damit dieses Fenster **rate-unabhängig** 1,37 s bzw.
> 42,7 ms bleibt.

## 4. Gemessene Werte (dieser Workspace)

| Messung | Wert |
|---|---|
| DSP- und Modelltests | 224 Checks, 0 Fehler |
| ResonanceNet-S Parameter | 104 609 (float32, ca. 0,42 MB) |
| Inferenz (2 vCPU, `-O2`) | 8,30 ms/Patch |
| C++ vs. PyTorch | max. Abweichung 1,79e-7 |
| Hold-out 400 Patches | Band-F1 0,865, Clip-FPR 0,021 |
| Ablation (32 Engine-Patches) | Netz F1 1,00/FPR 0,00, Heuristik F1 0,67/FPR 1,00 |
| Frequenzgenauigkeit (4096-FFT) | 0,22 Hz bei 1237,4 Hz, Q 80 |
| Demo-Absenkung (Depth 18, Auto-Q, WIDTH 16) | 12,6 / 18,7 / 18,1 dB bei 640 / 1180 / 1730 Hz |
| Demo-Notch-Frequenzen | 639,54 / 1180,13 / 1729,75 Hz (dazu eine Resonanz bei 904,51 Hz) |
| Notch-Q (reiner Howl) | 16,0 bei WIDTH 16; bis 80 bei WIDTH 80 |
| Patch | 64 × 256 float32 = 64 KB, Veröffentlichung ~10,7 ms; Worker-Poll 15 ms |
| Modellparameter (großer Core-ML-Pfad) | 1 210 513 (Konstruktion, `training/model.py`) |
| Trainingsdaten | 1500/250/400 Patches, Erzeugung 400,8 s, Werte 0…1 |
| Hochrate 96/192 kHz | F1 1,00/FPR 0,00 auf je 12 Engine-Patches; 15,8×/7,6× Echtzeit |
| Training | 34 Epochen, 86,7 s, bestes Val-Loss 0,1038 |

Nicht gemessen: Core-ML-Inferenz des großen Modells, Speicherbedarf,
Audio-Dropouts, Latenz in Logic und Klangurteil. Das eingebettete
ResonanceNet-S ist mit 8,30 ms/Patch auf 2 vCPUs gemessen; der M3-Wert fehlt.
Diese Werte gehören nach einem Lauf auf dem Ziel-Mac in die Tabelle – mit
macOS- und Xcode-Version.

## 5. Bewusste Sicherheitsentscheidungen

1. **Kein KI-Veto.** Die Maske kann Erkennungen verstärken und den Music Guard
   überstimmen, aber nie eine DSP-Erkennung verwerfen. Solange kein auf echten
   Aufnahmen validiertes Modell existiert, wäre ein Veto ein Risiko für die
   Bühne.
2. **Strenge Aktualität.** Masken älter als 500 ms werden ignoriert; bei
   Host-Stopp, Thread-Stall oder fehlendem Modell läuft alles wie vorher.
3. **Keine Allokation im Callback.** Patch und Maske sind feste Puffer; die
   Queue verwirft im Vollfall die neueste Nachricht statt zu warten.
4. **Modellwahl zur Laufzeit.** Fehlt `ResonanceFeedback.mlmodelc`, läuft das
   eingebettete ResonanceNet-S; nur wenn auch das fehlt, greift die
   Built-in-Heuristik. Die Statuszeile zeigt `NEURAL`, `CORE ML` oder `BUILTIN`.

## 6. Offene Punkte

1. ResonanceNet-S auf echten Loops (Sprache, Gesang, Chor, Instrumente,
   Becken) fine-tunen und gegen den DSP-Baseline vergleichen. Der aktuelle
   Hold-out ist synthetisch.
2. Das große Core-ML-Modell trainieren; `benchmark_coreml.py` auf dem M3
   ausführen und p50/p95 dokumentieren.
3. AU in Logic laden, `auval` laufen lassen, Latenz und Dropouts messen.
4. GUI auf macOS rendern und visuell prüfen.
5. Optional: Modell im Bundle mitliefern (Resources) und signieren.

## 7. Reproduzieren

```bash
# DSP + AI-Vertrag
g++ -O2 -std=c++20 -I Source -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp -o /tmp/defb_tests && /tmp/defb_tests

# Demo neu rendern
g++ -O2 -std=c++20 -I Source/dsp demo/render_demo.cpp \
    Source/dsp/DeFeedbackEngine.cpp -o /tmp/demo_render && /tmp/demo_render

# Trainingsdaten (nur numpy)
python3 training/synthesize.py --patches 4000
```

Der macOS-Build läuft über `.github/workflows/build-macos.yml`
(Universal-Binary, DSP-Tests, `auval`, ZIP-Artefakte).
