# Changelog

## Unreleased

### NoiseNet-S v2 – echtes Sprachmaterial und neu kalibriertes Netz (2026-12-21)

* **Netz B auf v2 umgestellt:** NoiseNet-S nutzt jetzt 4 Eingangskanäle
  (Pegel, Δ8, Δ32, lokaler Spektralkontrast ±4 Bänder / 9), CNN 4→16→16,
  Squeeze-Excitation 16→8→16, lokalen Skip-Kopf je Band und einen kausalen
  GRU 32; 105 002 Parameter, `Source/ai/NoiseWeights.h` (SHA-256
  `7d40a197…3216`). Presence und Clip sind per Temperatur kalibriert.
* **Echte Sprache im Training:** LibriSpeech Mini (OpenSLR SLR31, CC BY 4.0,
  Attribution in `DATASET_LICENSES.md`) wird per `training/prepare_speech.py`
  MD5-geprüft geladen; `training/noise_data.py` mischt `train-clean-5` mit
  synthetischen Quellen, 8 Rauschtypen, SNR −8…+28 dB/28–42 dB, kurzem Raum
  und „Air“. Val/Test aus `dev-clean-2` sind nach Sprechern getrennt.
* **Hold-out (Mixed-Test 400, 247 mit echter Sprache):** Precision 0,892 /
  Recall 0,961 / **F1 0,925** (echte Sprache 0,927), Brier 0,049, ECE 0,030;
  Synthetic-Test 400 F1 0,935; Legacy-Synthetic 200 F1 0,934. Alte v1 auf
  demselben Mixed-Test: F1 0,695 (echte Sprache 0,672).
* **C++-Inferenz und Tests:** `NoiseMaskModel.cpp` auf v2 mit
  `thread_local`-Puffern; C++ = PyTorch 2,98e-7 (Presence), 3,73e-9 (Clip);
  p95 rund 8,3 ms/Patch auf 2 vCPUs (8,30–8,83 ms in vier Läufen).
  `tests/NoiseReference.h` neu erzeugt, C++-Float-Literale ohne `0f`-Fehler.
  Der Engine-Integrationstest ist ohne Feedback-Notch isoliert; zusammen
  23 Noise-Checks und 224 DSP-Checks = 247 Checks grün.
* **NoiseSuppressor neu abgestimmt:** lineare Absenkung `R × (1 − presence)`,
  Tiefton-Schutz (20 % unter 1,5 kHz), Absenken sofort / Erholen 0,5 pro Hop,
  Frequenzglättung über 3 Bänder. Die beiden betroffenen Tests nutzen jetzt
  einen 2-kHz-Ton (1 kHz wird absichtlich nur mit 20 % abgesenkt).
* **End-to-End-Prüfung:** `training/noise_e2e_harness.cpp` und
  `training/eval_noise_e2e.py` (exakter C++-Pfad, 5 gehaltene Sprecher, 6,5 s,
  8 dB SNR, 12 dB, ab 2 s nach KI-Warm-up). Speech: SI-SDR **+1,61 dB**,
  STOI −0,016; Vocals +1,50 / −0,011; Music +1,05 / −0,009; jeder Clip
  gewinnt SI-SDR. Die STOI-Abnahme ist eine Eigenschaft der Band-Gain-
  Unterdrückung bei 8 dB SNR (separate Python-STFT-Simulation mit linearer
  Vollband-Absenkung und Orakel-Bandmaske: +2,42 dB / −0,035; kein C++-Wert)
  und braucht Hörtests; Details in `BENCHMARKS.md`.
* **Optimierung:** `training/optimize_noise.py` auf v2 aktualisiert: Pruning
  20/40 % F1 0,923/0,924, dynamisches INT8 0,118 MB F1 0,925; float32 bleibt
  ausgeliefert.
* **Dokumente:** `MODEL_REGISTRY.md`, `AI_ARCHITECTURE.md`, `BENCHMARKS.md`,
  `TRAINING_GUIDE.md`, `DEVELOPMENT_PROGRESS.md`, `CHANGELOG.md`,
  `training/README.md` und `DATASET_LICENSES.md` auf v2 und den ehrlichen
  E2E-Stand gebracht.
* **Offen:** Der E2E-Lauf zeigt auf dem Hum-Clip 2 Feedback-Notches trotz
  Sensitivität 24 dB (separater Fehlauslöser im Feedback-Pfad). JUCE-Build,
  Logic/AU/VST3, GUI, echte Raum-/Mikrofonaufnahmen, Hörtests und ein
  Vergleich gegen kommerzielle Modelle stehen weiter aus.

### Behoben
* **Sample-Rate-Lücke von ResonanceNet-S:** Bei 96/192 kHz schrumpfte das
  64-Frame-Fenster auf ein Drittel bzw. ein Viertel der Trainingszeit. Die
  Engine dezimiert AI-Frames jetzt (1/2/4) und nutzt eine rate-abhängige
  AI-FFT (2048/4096/8192). Patch-Fenster 1,365 s und FFT ~42,7 ms bleiben
  konstant; Hochraten-Ablation F1 1,00/FPR 0,00, 15,8×/7,6× Echtzeit.

### Hinzugefügt
* **Netz B – NoiseNet-S und hybrider NoiseSuppressor (2026-12-21):** Ein
  trainiertes, eingebettetes Netz (104 609 Parameter, C++ = PyTorch 2,38e-7)
  erkennt je Band, ob eine gewollte Quelle vorhanden ist; die neue DSP-Stufe
  (`Source/dsp/NoiseSuppressor`) senkt nur Bänder ohne Quelle mit geglätteten
  Band-Gains ab, inklusive klassischem Fallback ohne KI-Maske. Modi
  Speech/Vocals/Music, 0 dB Bypass (0 Samples Latenz), aktiv 2047 Samples
  Latenz. Plugin-Parameter `noiseReduction`/`noiseMode`, Worker-Aufruf und
  Latenzmeldung ergänzt; 22 neue Checks in `tests/noise_test.cpp`.
* **Closed-Loop-Simulator** (`training/simulator.py`): rekursive
  Rückkopplungsschleife über Raumimpulsantworten, 6 Raumtypen, Mikrofonbewegung,
  8 Störgeräusche, Sprache/Gesang/Musik.
* **Trainingswerkzeuge** `training/train_noise.py` (mit `--resume`) und
  `training/optimize_noise.py` (Pruning-/INT8-Studie).
* **Projektdokumente:** `AI_ARCHITECTURE.md`, `TRAINING_GUIDE.md`,
  `DATASET_LICENSES.md`, `BENCHMARKS.md`, `DEVELOPMENT_PROGRESS.md`,
  `MODEL_REGISTRY.md`, `LIVE_TEST_PLAN.md`.
* **Host-State-Roundtrip-Test** (`tests/state_test.cpp`, CMake-Ziel
  `defb_state_tests`): Parameter, Preset-Index und gespeicherte feste Filter
  werden gespeichert, verändert und wieder geladen; fremde oder unlesbare
  Zustände bleiben wirkungslos. 28 Codec-Checks laufen lokal, 28 weitere
  Checks gegen den echten `DeFeedbackAudioProcessor` in der macOS-CI.
* **Filter Manager** im neuen MANAGER-Panel: Liste mit ID, Frequenz, Tiefe,
  Q und Typ, Mehrfachauswahl, Duplizieren, Sperren, Gruppenlöschen,
  Sortieren, CSV-Import/Export und 20-Schritt-Undo/Redo.
* **Raumprofile**: EXP/IMP im Manager speichert die festen Filter als CSV;
  der Dateiname ist der Profilname, der Import setzt die Filter wieder fest.
* **Feedback History**: Erkennungen, Onset-Cuts, Releases, manuelle Edits,
  Sperren, CLEAR und Restore werden mit Engine-Zeit aufgezeichnet. Export als
  CSV oder JSON; Live-Ansicht im Manager-Panel.
* Tests für Hochrate, Patch-Fenster, History-Serialisierung,
  Filter-CSV-Roundtrip, Phantom-Release und Manager-Geometrie; Gesamtzahl
  damals 202 Checks. Das Inferenz-Timing misst CPU-Zeit statt Wanduhr, damit
  Lastspitzen des CI-Runners den 10-ms-Gate nicht fälschlich auslösen.
* **Echtzeit-Allokationstest:** Der DSP-Korpus misst jetzt den globalen
  Allokator während `process()`, mit Positivkontrolle. 44,1/48/96 kHz, alle
  pluginval-Blockgrößen 64–1024, ein manueller Filter, ein Host-State-Restore
  und ein aktiver Auto-Notch kommen ohne Allokation aus; 22 neue Checks,
  Gesamtzahl 224. Die AudioProcessor-Stufe prüft dasselbe am echten
  `processBlock`, pluginval Stufe 9 am gebauten VST3.
* pluginval 2.0.0-beta3 prüft die VST3 in der CI schrittweise auf Stufe 5–10;
  auval und die Installer-Tests bleiben grün.

### Geändert
* `restoreNotches` erhält jetzt die gespeicherten Sperr-/Manuell-Flags, damit
  Undo und Import den Filterzustand exakt wiederherstellen.
* Dokumentation auf 224 Checks und den neuen Manager-Stand aktualisiert.
* `AudioParameterBool` durch zweistufige `AudioParameterChoice`-Parameter
  ersetzt: Ein roher Host-Wert wie 0,81 wird jetzt auf 0/1 geschnappt und
  besteht die State-Restoration auf Stufe 8.

## 1.2.0 — 2026-12-12

### Behoben
* Fehlalarm G13: musikalische Resonanzen (u. a. 967,75 Hz im Demo-Material)
  werden nicht mehr als Feedback bestätigt. Neue Tore: Frequenzstabilität
  (`longSteady`, `stationary`), relative Wachstumsbewertung, Isolation
  ±1/6 Oktave, Mindesthistorie.
* Glissando, gehaltener Ton unter dem Programm und Pfeifton mit Vibrato lösen
  keinen Filter mehr aus.
* Gegenphasige Stereo-Signale werden erkannt (Analyse je Kanal, binweises
  Maximum statt Mono-Summe).
* Start-Transient des Streams wird nicht mehr als Wachstum gedeutet
  (Warm-up von ~53 ms).

### Hinzugefügt
* **ResonanceNet-S**: echtes, trainiertes kausales CNN+GRU mit 104 609
  Parametern, als float32 in `Source/ai/NeuralWeights.h` eingebettet und in
  C++ (`NeuralMaskModel.cpp`) ausgeführt. Kein Core ML nötig, offline, ohne
  zusätzliche Latenz. Hold-out (400 synthetische Patches): Band-F1 0,865,
  Clip-FPR 0,021; Ablation im DSP-Pfad: F1 1,00/FPR 0,00 gegen 0,67/1,00 der
  Heuristik. C++-Inferenz = PyTorch bis 1,8e-7, 8,30 ms/Patch auf 2 vCPUs.
* Reproduzierbare Trainingspipeline `training/train_neural.py` inklusive
  synthetischem Datensatz, harten Negativen, Cache, Metriken und Export.
* 18 Werkspresets statt fünf (u. a. Chor, Gitarre, Drums, Klavier, Bläser,
  Streicher, Worship, Theater, Konferenz, Podcast, Ring-Out).
* `docs/NEURAL_MODEL.md` mit Architektur, Trainingsdaten, Messwerten,
  Integration, Reproduktion und Grenzen.
* Betriebsmodi **Analyze** (erkennen und anzeigen, Audio unverändert) und
  **Manual** (nur eigene Filter, keine Erkennung). Bestehende Parameterwerte
  0–2 bleiben gültig.
* Negativer Testkorpus (Orgel, Gesang, Klavier, Streicher, Glissando, Vibrato,
  Raumresonanz, Programm-Anstieg, gehaltener Ton, Stille, Rauschen).
* Robustheitstests für 44,1–192 kHz, Blockgrößen 1–2048, NaN/Inf, Stille.
* Dokumentation: `docs/PRODUCTION_AUDIT.md`, `docs/MASTER_CHECKLIST.md`,
  `docs/ARCHITECTURE.md`, `docs/TEST_REPORT.md`, `docs/PERFORMANCE_REPORT.md`,
  `docs/RELEASE_READINESS.md`, `docs/DEVELOPMENT_STATE.md`.

### Geändert
* Modellwahl: installiertes Core ML → eingebettetes ResonanceNet-S →
  Built-in-Heuristik. Die Statuszeile zeigt `NEURAL`, `CORE ML` oder `BUILTIN`.
* KI-Evidenz kann eine Entscheidung beschleunigen, aber nicht mehr allein
  auslösen (`aiStrong` verlangt Stabilität und Evidenz).
* Rechenbudget: 31,4× Echtzeit (vorher ~45×) durch die zweite FFT-Stufe.

## 1.1.0
* Welle 1: LOCK/feste Filter, manuelle Filter, Zustandsspeicherung, 24 Filter,
  Q 8–80, Presets, EQ-Kurve, Tooltips.
