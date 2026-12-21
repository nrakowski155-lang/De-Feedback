# Development Progress

Stand: 2026-12-21. Diese Datei ist die laufende Fortschrittsdatei. Jede
Sitzung trägt oben einen neuen Block ein und lässt ältere Blöcke stehen.

## Integrations-Block 2026-12-21 (Netz B im Hauptzweig)

Branch `freebuff/e88dd39e053dc18905c4fea4` (Commit `f6a3929`) per Fast-Forward
in den Arbeitsbranch übernommen. Ziel: Netz B in Logic Pro testbar machen und
also neue PKG über die macOS-CI veröffentlichen. Der Feedback-Algorithmus
(proaktive Spur, Onset-Spur, Fast Lane, Schwellen) bleibt unverändert.

### In diesem Block umgesetzt und geprüft

| Punkt | Umsetzung | Nachweis |
| --- | --- | --- |
| Stimmschutz | `NoiseSuppressor`: Gewicht `(1 − clamp(presence/Schwelle, 0, 1))²`; Schwellen Speech 0,85 / Vocals 0,50 / Music 0,25; Kappung 100/80/50 %; Pegel-Gate über den lautesten Bin des Frames statt je Band | Presence 0,9 → 0,00 dB; Speech 0,5 → −2,03 dB; Vocals 0,5 → 0,00 dB; Vocals 0,1 → −6,14 dB; Rauschbänder 7,5 und 12 kHz (Presence 0) → je −12,00 dB (vorher −9,0 / −6,0 dB durch Band-Gate-Verdünnung) |
| Latenz-API | `Engine::isNoiseStageActive()`; `getNoiseLatencySamples/Ms` = 0 außer Hunt/Dynamic mit Reduktion > 0,05 dB; Puffer-Reset beim Ein-/Ausstieg der Stufe (Hunt → Analyze → Hunt) | 4 Latenz-Checks + Reaktivierungs-Check (max. Pegel 0,00e+00) in `tests/noise_test.cpp` |
| Plugin-Latenz | `collectParameters()`; `prepareToPlay()` setzt Parameter und Latenz; `processBlock()` veröffentlicht die effektive Latenz nur lock-free (`pendingLatency`), ein 25-ms-Timer auf dem Message-Thread ruft `setLatencySamples()` bei Änderung (kein Host-Aufruf im Audio-Callback); AI-Worker und Engine nutzen dieselbe Regel `Engine::isNoiseStageActive(Parameters)` | `tests/state_test.cpp`: Latenz 0 ↔ 2047 bei Preset-, Modus- und dB-Wechsel, alle 18 Presets, `processBlock` ohne Allokation |
| Presets | 8 von 18 Presets aktivieren Netz B (Studio Dynamic 12/Vocals, Speech 12/Speech, Full Band 6/Music, Choir & Ensemble 6/Music, Worship 6/Music, Conference 12/Speech, Podcast Studio 18/Speech, Singer-Songwriter 9/Vocals); übrige 0/Speech; `setCurrentProgram()` setzt beide Parameter | Preset-Checks in `tests/state_test.cpp` |
| Editor | 7. Hauptregler DENOISE (0–24 dB in 1-dB-Schritten, „OFF“ bei 0, Anzeige = Audio-Wert), Tasten SPEECH/VOCALS/MUSIC, Statuszeile über dem Footer („DENOISE 18 dB SPEECH +42.6 ms · -6.2 dB NN“ bzw. „STANDBY“; Live-Absenkung mit NN/DSP-Kennzeichnung aus dem parallelen Editor-Commit auf `main` übernommen), Tooltips, Untertitel „NOISE AI“ | Offscreen-Render mit JUCE 8.0.9 bei 840×580 und 672×464 gesichtet (Linux-VM, DejaVu); nicht auf macOS/Logic |
| Editor-Fehler behoben | `SliderAttachment` (JUCE 8) überschreibt `textFromValueFunction` → kompakte Anzeige danach installiert; `drawText` mit UTF-8-Literal „·“ → `String::fromUTF8` | Vorher „24.0000038“/„99.9999924“ und „Â·“, danach „24“/„100“ und „·“ im Render |
| Prädiktion | Zusätzlicher „approach“-Vorhersagezweig experimentell geprüft und verworfen (Dips auf gehaltenem Akkord, 660 Hz, ~9 dB unter Programm); bestehende Onset-, Fast-Lane- und proaktive Spur unverändert | Analyse in `/tmp`-Proben, kein Code übernommen |
| Tests | Noise 33, State 73 (28 Codec + 45 Processor), DSP 224 | **330 Checks, 0 Fehler** lokal in der Linux-VM |
| CI | `.github/workflows/build-macos.yml`: neuer Schritt „Run noise tests“ führt `defb_noise_tests` neben DSP- und State-Tests aus | Workflow-Diff; macOS-Lauf folgt mit dem Push |
| Build-Nachweis | JUCE 8.0.9 geklont; mit CMake/Ninja und extrahierten Ubuntu-Headern (X11-Kern, FreeType, Fontconfig, zlib) `defb_state_tests`, `defb_dsp_tests`, `defb_noise_tests` gebaut und ausgeführt (ALSA=0, X11-Extras=0) | `PluginProcessor.cpp` und `PluginEditor.cpp` kompiliert und gelinkt; vollen macOS-Build (AU/VST3, auval, pluginval, PKG) macht die CI |

### Ehrliche Grenzen

* Kein macOS/Xcode, kein Logic Pro, kein Audio-Gerät, kein X-Display: Der
  echte AU-Test, pluginval, Hörtest und die native macOS-Darstellung des
  Editors stehen aus (CI bzw. Nutzer-Test).
* „Rückkopplung vor der Hörbarkeit entfernen“ ist mit synthetischen Messungen
  belegt (erste Reaktion ~70 ms, schnelle Howls werden im Aufbau geschnitten),
  nicht mit einem Hörtest. Der zusätzliche „approach“-Detektor war nicht
  zuverlässig und wurde deshalb nicht eingebaut.
* Der Stimmschutz ist messtechnisch belegt (siehe oben); mit echter Stimme ist
  er erst im Hörtest vollständig überprüfbar.
* Netz B ist vollständig synthetisch trainiert; Felddaten fehlen.

### Arbeitsbranch / Repo

Branch `freebuff/181bf6091d3b11a2c6422f0b` (Merge `f6a3929`). Push auf `main`
und CI-Lauf (Build, Tests, pluginval, PKG, Rolling-Release `latest`) werden im
Anschluss an diesen Block ausgeführt.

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
