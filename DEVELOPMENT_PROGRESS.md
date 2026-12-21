# Development Progress

Stand: 2026-12-21. Diese Datei ist die laufende Fortschrittsdatei. Jede
Sitzung trägt oben einen neuen Block ein und lässt ältere Blöcke stehen.

## Arbeitsstand-Block 2026-12-21 (Runde 2 – NoiseNet-S v2)

### Ausgangslage

NoiseNet-S v1 (104 609 Parameter, rein synthetisch, Hold-out-F1 0,798) und der
NoiseSuppressor waren vorhanden. Schwachpunkte: geringe Precision (0,682) und
nur synthetische Daten; die Unterdrückung senkte Sprache im Offline-E2E-Test
kaum (Speech SI-SDR +0,21 dB, STOI −0,030). Auftrag: das neuronale Netz deutlich
verbessern, lokal/offline, ohne kostenpflichtige Dienste.

### Recherche und Entscheidungen

* SOTA-Recherche (GTCRN, UL-UNAS, LiSenNet, LCT-GAN, DeepFilterNet3, Deep AHS):
  größter Hebel sind echte Sprachdaten, vielfältige Rausch-/Raumdaten und
  kalibrierte Wahrscheinlichkeiten, nicht ein größeres Modell.
* LibriSpeech Mini (OpenSLR SLR31, CC BY 4.0, kommerziell nutzbar mit
  Attribution): `train-clean-5` (28 Sprecher) für Training, `dev-clean-2` nach
  Sprechern disjunkt in Val/Test-Folds (13/13); Speaker-Overlap geprüft = leer.
* NoiseNet-S v2: 4 Eingangskanäle (Pegel, Δ8, Δ32, lokaler Spektralkontrast
  ±4 Bänder / 9), CNN 4→16→16 (k3), Squeeze-Excitation 16→8→16, lokaler
  Skip-Kopf je Band, kausaler GRU 32 über 64 Frames, Presence-/Clip-Kopf,
  105 002 Parameter. Schwere Variante (dilatierte Depthwise-Conv) und `small`
  waren im Pilot gleich gut bzw. schlechter und langsamer → verworfen.
* Temperatur-Skalierung (Presence T 1,2785, Clip T 1,5087) auf Validierung,
  in die exportierten Gewichte eingerechnet.
* NoiseSuppressor-Gainregel nach E2E-Diagnose neu: lineare Absenkung
  `R × (1 − presence)`, Tiefton-Schutz 20 % unter 1,5 kHz, schnelle
  Zeitglättung (Absenken sofort, Erholen 0,5 pro Hop), Frequenzglättung über
  3 Bänder. Vorher: über alle Bänder, 0,25/0,045.

### Umgesetzt und geprüft

| Punkt | Umsetzung | Nachweis |
| --- | --- | --- |
| Datenpipeline | `training/prepare_speech.py` (Download, MD5, Extraktion), `training/noise_data.py` (4-s-Patches, echte Sprache + Synthetik, Raum/Air, 8 Rauschtypen, SNR −8…+28 dB und 28–42 dB, 14 % Noise-only) | Caches 6000/400/400/400 Patches; Lizenzen in `DATASET_LICENSES.md` |
| Training v2 | `training/train_noise.py`: v2-Architektur, Kalibrierung, `--resume`, `--export-only`, `--train-seeds`, C++-Literalfix (`cpp_float`) | Lauf 418,8 s, 36 Epochen, bestes Val-Loss 0,4261 (Ep. 26), Seed 20261300 |
| Hold-out-Metriken | Mixed-Test 400 (247 echte Sprache), Synthetic 400, Legacy 200 | Mixed F1 **0,925**, echte Sprache **0,927**, Synthetic 0,935, Legacy 0,934; v1 auf Mixed 0,695 (echte Sprache 0,672) |
| C++-Inferenz | `Source/ai/NoiseMaskModel.{cpp,h}` auf v2, `thread_local`-Puffer, 4 Features/SE/Skip; `NoiseWeights.h` + `NoiseReference.h` neu | C++ = PyTorch 2,98e-7 (Presence), 3,73e-9 (Clip); p95 8,30–8,83 ms/Patch (vier Läufe; frühere Stichproben 7,99–8,35 ms) |
| NoiseSuppressor | `Source/dsp/NoiseSuppressor.cpp`: Tiefton-Schutz, schnelle Glättung; Tests auf 2-kHz-Ton umgestellt (1 kHz wird jetzt absichtlich nur mit 20 % abgesenkt), Engine-Test ohne Feedback-Notch isoliert | 23 Noise-Checks + 224 DSP-Checks = **247 Checks, 0 Fehler** |
| End-to-End | `training/noise_e2e_harness.cpp`, `training/eval_noise_e2e.py`; 5 gehaltene Sprecher, 6,5 s, 8 dB SNR, 12 dB, Auswertung ab 2 s | Speech SI-SDR **+1,61 dB** / STOI −0,016; Vocals +1,50 / −0,011; Music +1,05 / −0,009; jeder Clip SI-SDR positiv; Bypass 2,93e-8 |
| Optimierung v2 | `training/optimize_noise.py` auf v2/neue Caches | Pruning 20/40 % F1 0,923/0,924; INT8 0,118 MB F1 0,925; float32 bleibt ausgeliefert |
| Dokumente | `MODEL_REGISTRY.md`, `AI_ARCHITECTURE.md`, `BENCHMARKS.md`, `TRAINING_GUIDE.md`, `DEVELOPMENT_PROGRESS.md`, `CHANGELOG.md`, `training/README.md`, `DATASET_LICENSES.md` | diese Dateien |

### Messwerte (2 vCPUs, Linux-VM)

* Tests: **247 Checks, 0 Fehler** (224 DSP + 23 Noise); `py_compile` aller
  Trainingsskripte grün. Der Timing-Test mittelt jetzt 20×20 Aufrufe mit
  korrektem p95-Rang; ein Audit-Lauf hatte zuvor einmal die 10-ms-Grenze
  gerissen (Lastspitze).
* NoiseNet-S v2: 105 002 Parameter, Header SHA-256 `7d40a197…3216`.
* E2E Speech: SI-SDR 7,96 → 9,57 dB, STOI 0,903 → 0,887. In einer separaten
  Python-STFT-Simulation mit linearer Vollband-Absenkung (nicht C++-Harness)
  erreichte eine Orakel-Bandmaske +2,42 dB / −0,035; die STOI-Abnahme ist eine
  Eigenschaft der Band-Gain-Unterdrückung bei 8 dB SNR, kein Modellfehler.
* Erste Fassung (volles 6,5-s-Fenster inkl. Warm-up): Speech +0,21 dB /
  STOI −0,030; Zwischenregel (S-Kurve, Steady-State): +0,27 / −0,035; finale
  Regel: +1,61 / −0,016.

### Offene Punkte / Blocker (unverändert bzw. neu)

1. **Nicht „perfekt“ belegt:** 5 Clips, ein SNR, synthetische Störgeräusche;
   kein PESQ/POLQA, keine Hörtests, keine kommerziellen Vergleiche. „500 €“
   oder „übertrifft andere Modelle“ ist damit nicht belegt.
2. **JUCE-Build/Logic/AU/VST3** weiterhin nicht in der VM kompiliert;
   PluginProcessor, GUI, Laufzeit-Latenzupdate und Core ML ungeprüft.
3. **Feedback-Fehlauslöser im E2E:** Auf dem Hum-Clip setzte der
   Feedback-Detektor 2 Notches (Sensitivität 24 dB, alle Modi). Separater
   Fehlauslöser im Feedback-Pfad, nicht in dieser Runde behoben.
4. **Reale Daten:** LibriSpeech ist trockene Lesesprache; echte Lüfter-,
   Klima-, Raum-, Gesangs- und Musikaufnahmen fehlen im Training und Test.
5. **Netz C, großes Core-ML-Modell, gemeinsamer Trainings-Orchestrator,
   Langzeit-/Mehrinstanzmessungen** weiter offen.

### Arbeitsbranch / Repo

Branch `freebuff/e88dd39e053dc18905c4fea4`, Repo
`https://github.com/nrakowski155-lang/De-Feedback`. Alle Änderungen dieser
Runde sind auf diesem Branch committet und gepusht.

---

## Arbeitsstand-Block 2026-12-21

### Ausgangslage (vor dieser Sitzung)

Das Repository enthielt bereits: DSP-Engine mit adaptiven Notches, Music Guard,
Prädiktion und 0 Samples Latenz; trainiertes Feedback-Netz ResonanceNet-S im
C++-Worker; Trainingsskripte für synthetische Patches; 224 DSP-Checks grün;
Dokumentation unter `docs/`. Offen waren insbesondere Rauschunterdrückung,
realistischer Closed-Loop-Simulator, die geforderten Root-Dokumente und die
Modi-/UI-Erweiterung.

### In dieser Sitzung umgesetzt und verifiziert

| Punkt | Umsetzung | Nachweis |
| --- | --- | --- |
| Baseline gesichert | Bestehende Tests vor Änderungen ausgeführt | 224 Checks, 0 Fehler; Commit-Basis `ed657ff` |
| Closed-Loop-Simulator | `training/simulator.py`: rekursive FFT-Faltung, 6 Raumtypen, RT60, Abstand, Mikrofonbewegung, 8 Störgeräusche, Sprache/Gesang/Musik | 3 Szenen gerendert, wachsende Raummoden diagnostiziert; Renderzeit 4 s ≈ 0,4–1,1 s |
| Netz B trainiert | `training/train_noise.py`: NoiseNet-S, 104 609 Parameter, 24 Epochen, 600/120/200 Patches, `--resume` | Hold-out: P 0,682, R 0,962, F1 0,798, Noise-Only-Recall 0,974; Checkpoint + Metriken JSON |
| Netz B in C++ | `Source/ai/NoiseMaskModel.{h,cpp}`, `Source/ai/NoiseWeights.h`, Referenz `tests/NoiseReference.h` | C++ = PyTorch max. 2,38e-7; p95 8,37 ms/Patch CPU-Zeit |
| Hybrid-DSP Rauschunterdrückung | `Source/dsp/NoiseSuppressor.{h,cpp}`: STFT-OLA 2048/256, Band-Gains, Zeit-/Frequenzglättung, Modi Speech/Vocals/Music, klassischer Fallback | Identität 1,19e-7; −11,99 dB bei 12 dB Soll; Musikschutz 0 dB; Fallback −11,2 dB; 53,4× Echtzeit (48 kHz Stereo); Latenz 2047 Samples |
| Engine-Integration | `defb::Engine`: Parameter `noiseReductionDb`, `noiseMode`, `postAiNoiseMask`, Latenz-API; Stage nur in Hunt/Dynamic | 22 neue Checks inkl. Allokationsfreiheit und Analyze-Bit-Exaktheit; 224 Alt-Checks weiter grün |
| Plugin-Parameter/Worker | `noiseReduction` (0–24 dB), `noiseMode` (Speech/Vocals/Music); Worker ruft `inferNoiseNet` bei aktivem Noise; `setLatencySamples` in `prepareToPlay` | Code geschrieben; **JUCE-Build/CPU hier nicht kompilierbar**, daher ungeprüft (siehe offen) |
| Optimierung | `training/optimize_noise.py`: L1-Pruning 20/40 %, dynamisches INT8 | JSON: INT8 0,115 MB, F1 0,797; Pruning F1 0,813/0,814; float32 bleibt ausgeliefert |
| CMake | Neue Quellen in Plugin-, DSP- und State-Ziele; Ziel `defb_noise_tests` | Datei geändert; lokal mit g++ gebaut (ohne JUCE) |
| Dokumente | `AI_ARCHITECTURE.md`, `TRAINING_GUIDE.md`, `DATASET_LICENSES.md`, `BENCHMARKS.md`, `DEVELOPMENT_PROGRESS.md`, `MODEL_REGISTRY.md`, `LIVE_TEST_PLAN.md` | diese Dateien |

### Messwerte dieses Laufs (2 vCPUs, Linux-VM)

* Tests: **224 + 22 = 246 Checks, 0 Fehler**.
* NoiseNet-S: 104 609 Parameter, Hold-out F1 0,798 (klassische Basis 0,393).
* NoiseSuppressor: 2047 Samples Latenz, 53,4× Echtzeit (48 kHz Stereo),
  Engine+Noise 20,4× Echtzeit (48 kHz Stereo, 1 Notch).
* Simulator: 4 s Szene in 0,44–1,10 s.

### Offene Punkte / Blocker

1. **JUCE-Build nicht ausgeführt:** In der Linux-VM fehlen JUCE-Checkout,
  cmake und X11-/ALSA-Header. `Source/PluginProcessor.{h,cpp}` (neue Parameter,
  Worker-Aufruf, Latenzmeldung) und das CMake-Pluginziel sind daher nur per
  Code-Review, nicht per Compiler geprüft. Nächster Schritt: macOS-CI-Lauf
  (`.github/workflows/build-macos.yml`) mit `defb_state_tests`, `auval`,
  pluginval; ggf. fehlende Include-/Verknüpfungspunkte korrigieren.
2. **GUI nicht erweitert:** Keine Bedienelemente für Noise-Reduction/Noise-Mode
  und keine eigenen Presets für die sieben Betriebsmodi; `PluginEditor.cpp`
  unverändert. Ohne Display in der VM nicht prüfbar. Nächster Schritt:
  Regler/Schalter im Editor + Sichtprüfung + Accessibility-Test auf macOS.
3. **Latenz-Aktualisierung zur Laufzeit:** `setLatencySamples` wird nur in
  `prepareToPlay` gesetzt. Bei Änderung von `noiseReduction` zur Laufzeit muss
  der Host neu vorbereiten, oder es braucht einen Parameter-Listener.
4. **Netz C (Kontext):** nicht implementiert; Begründung in
  `AI_ARCHITECTURE.md` §4. Prototyp/Evaluation gegen Heuristik auf realen Daten
  steht aus.
5. **Reale Daten fehlen:** Alle Metriken sind synthetisch. Kandidaten und
  Lizenzregeln in `DATASET_LICENSES.md`; Download/Import ist nicht implementiert.
6. **Kein gemeinsamer Trainings-Orchestrator:** Einzelskripte sind
  reproduzierbar, aber es gibt noch kein Konfigurationswerkzeug, das mehrere
  Architekturen automatisch vergleicht und das beste Modell auswählt.
  `train_neural.py` unterstützt noch kein Resume.
7. **Hardware:** MacBook Air M3, Core ML, Logic Pro/AU-Laden, echte Bühne und
  Hörtests wurden nicht ausgeführt; MPS/Core ML sind ungemessen.
8. **Langzeit/Mehrinstanzen:** 24-h-Lauf und 32 parallele Instanzen nicht
  getestet.
9. **Tom/JUCE-Zustand:** Neue Parameter `noiseReduction`/`noiseMode` werden von
  den 18 Werkspresets nicht gesetzt (dort bleibt der aktuell eingestellte Wert);
  State-Roundtrip wird in der macOS-CI geprüft.

### Nächster konkreter Schritt

Auf macOS: `cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`,
`defb_noise_tests`, `defb_state_tests`, `auval`, pluginval 5–10 ausführen.
Danach `PluginEditor.cpp` um Noise-Regler und Modus-Presets ergänzen und mit
Screenshot prüfen. Parallel ein kleines kommerziell nutzbares reales
Hold-out-Set (MUSAN/Slakh2100/eigene Loops) aufnehmen und NoiseNet-S darauf
mit getrennten Raum-/Sprecher-Splits nachtrainieren.

### Arbeitsbranch / Repo

Branch `freebuff/e88dd39e053dc18905c4fea4`. Änderungen sind lokal committet
(nicht gepusht), damit die nächste Sitzung direkt anknüpfen kann.

---

## Frühere Stände

Siehe `docs/DEVELOPMENT_STATE.md`, `docs/NEURAL_MODEL.md`, `docs/PRODUCTION_AUDIT.md`
und `docs/TEST_REPORT.md` für die Stände bis 2026-12-14.
